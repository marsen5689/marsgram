/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_ghost_read.h"

#include "apiwrap.h"
#include "base/unixtime.h"
#include "core/marsgram_settings.h"
#include "data/data_channel.h"
#include "data/data_forum_topic.h"
#include "data/data_histories.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_replies_list.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "storage/storage_account.h"

namespace Data {
namespace {

constexpr auto kEnabledPref = "ghost_read_enabled"_cs;
constexpr auto kOnActionPref = "ghost_read_on_action"_cs;
constexpr auto kExceptionsPref = "ghost_read_exceptions"_cs;
constexpr auto kLocalReadPref = "ghost_read_local"_cs;
constexpr auto kLocalReadVersion = quint32(1);
constexpr auto kLocalReadLimit = 2000;
constexpr auto kLocalContentsPref = "ghost_read_contents"_cs;
constexpr auto kLocalContentsVersion = quint32(1);
constexpr auto kLocalContentsLimit = 2000;
constexpr auto kLocalContentsPerPeerLimit = 90;

struct LocalRead {
	MsgId till = 0;
	int delta = 0;
	TimeId updated = 0;
};

// Chats read in this client without a read receipt. The server still
// counts their messages as unread, so after a restart the dialogs list
// would bring those counters back. For each such chat we keep the last
// message read here and how many of the messages the server counts as
// unread are already read locally, and correct the server values with
// them until the server read state catches up with the local one.
class LocalReadState final {
public:
	explicit LocalReadState(not_null<Main::Session*> session);

	[[nodiscard]] const LocalRead *find(PeerId peerId) const;
	void set(PeerId peerId, LocalRead value);
	void remove(PeerId peerId);

private:
	void load();
	void save();

	const not_null<Main::Session*> _session;
	base::flat_map<PeerId, LocalRead> _list;

};

LocalReadState::LocalReadState(not_null<Main::Session*> session)
: _session(session) {
	load();
}

const LocalRead *LocalReadState::find(PeerId peerId) const {
	const auto i = _list.find(peerId);
	return (i != end(_list)) ? &i->second : nullptr;
}

void LocalReadState::set(PeerId peerId, LocalRead value) {
	_list[peerId] = value;
	while (int(_list.size()) > kLocalReadLimit) {
		auto oldest = begin(_list);
		for (auto i = begin(_list); i != end(_list); ++i) {
			if (i->second.updated < oldest->second.updated) {
				oldest = i;
			}
		}
		_list.erase(oldest);
	}
	save();
}

void LocalReadState::remove(PeerId peerId) {
	if (_list.remove(peerId)) {
		save();
	}
}

void LocalReadState::load() {
	const auto serialized = _session->local().readPref<QByteArray>(
		kLocalReadPref);
	if (serialized.isEmpty()) {
		return;
	}
	auto stream = QDataStream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto version = quint32();
	auto count = quint32();
	stream >> version >> count;
	if (stream.status() != QDataStream::Ok
		|| version != kLocalReadVersion) {
		return;
	}
	for (auto i = quint32(); i != count; ++i) {
		auto peerId = quint64();
		auto till = qint64();
		auto delta = qint32();
		auto updated = qint32();
		stream >> peerId >> till >> delta >> updated;
		if (stream.status() != QDataStream::Ok) {
			_list.clear();
			return;
		} else if (till > 0 && delta >= 0) {
			_list.emplace(DeserializePeerId(peerId), LocalRead{
				.till = MsgId(till),
				.delta = delta,
				.updated = updated,
			});
		}
	}
}

void LocalReadState::save() {
	auto result = QByteArray();
	if (!_list.empty()) {
		auto stream = QDataStream(&result, QIODevice::WriteOnly);
		stream.setVersion(QDataStream::Qt_5_1);
		stream << kLocalReadVersion << quint32(_list.size());
		for (const auto &[peerId, value] : _list) {
			stream
				<< SerializePeerId(peerId)
				<< qint64(value.till.bare)
				<< qint32(value.delta)
				<< qint32(value.updated);
		}
	}
	_session->local().writePref<QByteArray>(kLocalReadPref, result);
}

[[nodiscard]] LocalReadState &LocalReads(not_null<Main::Session*> session) {
	static auto states = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<LocalReadState>>();
	auto i = states.find(session);
	if (i == end(states)) {
		i = states.emplace(
			session,
			std::make_unique<LocalReadState>(session)).first;
		session->lifetime().add([=] {
			states.remove(session);
		});
	}
	return *i->second;
}

struct LocalContents {
	MsgId topicRootId = 0;
	PeerId sublistPeerId = 0;
	TimeId reactions = 0;
	TimeId updated = 0;
	bool mention = false;
	bool media = false;

	[[nodiscard]] bool empty() const {
		return !mention && !media && !reactions;
	}
	[[nodiscard]] bool has(GhostReadContent content) const {
		return (content == GhostReadContent::Mentions)
			? mention
			: (reactions != 0);
	}
	void forget(GhostReadContent content) {
		if (content == GhostReadContent::Mentions) {
			mention = false;
		} else {
			reactions = 0;
		}
	}

	friend inline bool operator==(
		const LocalContents &,
		const LocalContents &) = default;
};

struct LocalContentsFilter {
	MsgId topicRootId = 0;
	PeerId sublistPeerId = 0;

	[[nodiscard]] bool contains(const LocalContents &entry) const {
		return (!topicRootId || entry.topicRootId == topicRootId)
			&& (!sublistPeerId || entry.sublistPeerId == sublistPeerId);
	}
};

// Mentions, reactions and voice messages read in this client without
// a read receipt, the server still reports them as unread.
class LocalContentsState final {
public:
	using Messages = base::flat_map<MsgId, LocalContents>;

	explicit LocalContentsState(not_null<Main::Session*> session);

	[[nodiscard]] bool empty() const;
	[[nodiscard]] const base::flat_map<PeerId, Messages> &list() const;
	[[nodiscard]] const LocalContents *find(
		PeerId peerId,
		MsgId msgId) const;
	[[nodiscard]] int count(
		PeerId peerId,
		GhostReadContent content,
		LocalContentsFilter filter) const;
	void set(PeerId peerId, MsgId msgId, LocalContents value);

	template <typename Callback>
	void change(PeerId peerId, Callback &&callback);

private:
	void load();
	void save();

	const not_null<Main::Session*> _session;
	base::flat_map<PeerId, Messages> _list;
	int _count = 0;

};

LocalContentsState::LocalContentsState(not_null<Main::Session*> session)
: _session(session) {
	load();
}

bool LocalContentsState::empty() const {
	return _list.empty();
}

auto LocalContentsState::list() const
-> const base::flat_map<PeerId, Messages> & {
	return _list;
}

const LocalContents *LocalContentsState::find(
		PeerId peerId,
		MsgId msgId) const {
	const auto i = _list.find(peerId);
	if (i == end(_list)) {
		return nullptr;
	}
	const auto j = i->second.find(msgId);
	return (j != end(i->second)) ? &j->second : nullptr;
}

int LocalContentsState::count(
		PeerId peerId,
		GhostReadContent content,
		LocalContentsFilter filter) const {
	const auto i = _list.find(peerId);
	if (i == end(_list)) {
		return 0;
	}
	auto result = 0;
	for (const auto &[msgId, entry] : i->second) {
		if (entry.has(content) && filter.contains(entry)) {
			++result;
		}
	}
	return result;
}

void LocalContentsState::set(
		PeerId peerId,
		MsgId msgId,
		LocalContents value) {
	auto &messages = _list[peerId];
	const auto i = messages.find(msgId);
	if (i != end(messages)) {
		i->second = value;
	} else {
		messages.emplace(msgId, value);
		++_count;
	}
	while (int(messages.size()) > kLocalContentsPerPeerLimit) {
		messages.erase(begin(messages));
		--_count;
	}
	while (_count > kLocalContentsLimit) {
		auto oldestPeer = begin(_list);
		auto oldest = begin(oldestPeer->second);
		for (auto i = begin(_list); i != end(_list); ++i) {
			for (auto j = begin(i->second); j != end(i->second); ++j) {
				if (j->second.updated < oldest->second.updated) {
					oldestPeer = i;
					oldest = j;
				}
			}
		}
		oldestPeer->second.erase(oldest);
		if (oldestPeer->second.empty()) {
			_list.erase(oldestPeer);
		}
		--_count;
	}
	save();
}

template <typename Callback>
void LocalContentsState::change(PeerId peerId, Callback &&callback) {
	const auto i = _list.find(peerId);
	if (i == end(_list)) {
		return;
	}
	auto changed = false;
	for (auto j = begin(i->second); j != end(i->second);) {
		const auto was = j->second;
		callback(j->first, j->second);
		if (j->second.empty()) {
			j = i->second.erase(j);
			--_count;
			changed = true;
		} else {
			changed = changed || !(j->second == was);
			++j;
		}
	}
	if (i->second.empty()) {
		_list.erase(i);
	}
	if (changed) {
		save();
	}
}

void LocalContentsState::load() {
	const auto serialized = _session->local().readPref<QByteArray>(
		kLocalContentsPref);
	if (serialized.isEmpty()) {
		return;
	}
	auto stream = QDataStream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto version = quint32();
	auto count = quint32();
	stream >> version >> count;
	if (stream.status() != QDataStream::Ok
		|| version != kLocalContentsVersion) {
		return;
	}
	for (auto i = quint32(); i != count; ++i) {
		auto peerId = quint64();
		auto msgId = qint64();
		auto topicRootId = qint64();
		auto sublistPeerId = quint64();
		auto reactions = qint32();
		auto updated = qint32();
		auto mention = qint32();
		auto media = qint32();
		stream
			>> peerId
			>> msgId
			>> topicRootId
			>> sublistPeerId
			>> reactions
			>> updated
			>> mention
			>> media;
		if (stream.status() != QDataStream::Ok) {
			_list.clear();
			_count = 0;
			return;
		}
		const auto value = LocalContents{
			.topicRootId = MsgId(topicRootId),
			.sublistPeerId = DeserializePeerId(sublistPeerId),
			.reactions = reactions,
			.updated = updated,
			.mention = (mention != 0),
			.media = (media != 0),
		};
		if (msgId > 0 && !value.empty()) {
			const auto peer = DeserializePeerId(peerId);
			if (_list[peer].emplace(MsgId(msgId), value).second) {
				++_count;
			}
		}
	}
}

void LocalContentsState::save() {
	auto result = QByteArray();
	if (!_list.empty()) {
		auto stream = QDataStream(&result, QIODevice::WriteOnly);
		stream.setVersion(QDataStream::Qt_5_1);
		stream << kLocalContentsVersion << quint32(_count);
		for (const auto &[peerId, messages] : _list) {
			for (const auto &[msgId, value] : messages) {
				stream
					<< SerializePeerId(peerId)
					<< qint64(msgId.bare)
					<< qint64(value.topicRootId.bare)
					<< SerializePeerId(value.sublistPeerId)
					<< qint32(value.reactions)
					<< qint32(value.updated)
					<< qint32(value.mention ? 1 : 0)
					<< qint32(value.media ? 1 : 0);
			}
		}
	}
	_session->local().writePref<QByteArray>(kLocalContentsPref, result);
}

[[nodiscard]] LocalContentsState &LocalContentsFor(
		not_null<Main::Session*> session) {
	static auto states = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<LocalContentsState>>();
	auto i = states.find(session);
	if (i == end(states)) {
		i = states.emplace(
			session,
			std::make_unique<LocalContentsState>(session)).first;
		session->lifetime().add([=] {
			states.remove(session);
		});
	}
	return *i->second;
}

[[nodiscard]] LocalContentsFilter FilterFor(not_null<Thread*> thread) {
	if (const auto topic = thread->asTopic()) {
		return { .topicRootId = topic->rootId() };
	} else if (const auto sublist = thread->asSublist()) {
		return { .sublistPeerId = sublist->sublistPeer()->id };
	}
	return {};
}

[[nodiscard]] TimeId LastUnreadReactionDate(
		const MTPMessageReactions &reactions) {
	auto result = TimeId();
	if (const auto recent = reactions.data().vrecent_reactions()) {
		for (const auto &reaction : recent->v) {
			const auto &fields = reaction.data();
			if (fields.is_unread()) {
				result = std::max(result, TimeId(fields.vdate().v));
			}
		}
	}
	return result;
}

void SendContentsReadRequest(not_null<Thread*> thread) {
	const auto peer = thread->owningHistory()->peer;
	const auto session = &peer->session();
	const auto filter = FilterFor(thread);
	auto ids = QVector<MTPint>();
	LocalContentsFor(session).change(peer->id, [&](
			MsgId msgId,
			LocalContents &entry) {
		if (filter.contains(entry)) {
			ids.push_back(MTP_int(msgId));
			entry = {};
		}
	});
	if (ids.isEmpty()) {
		return;
	}
	const auto api = &session->api();
	if (const auto channel = peer->asChannel()) {
		api->request(MTPchannels_ReadMessageContents(
			channel->inputChannel(),
			MTP_vector<MTPint>(ids)
		)).send();
	} else {
		api->request(MTPmessages_ReadMessageContents(
			MTP_vector<MTPint>(ids)
		)).done([=](const MTPmessages_AffectedMessages &result) {
			session->api().applyAffectedMessages(peer, result);
		}).send();
	}
}

[[nodiscard]] QByteArray SerializeExceptions(const std::vector<PeerId> &list) {
	auto result = QByteArray();
	if (list.empty()) {
		return result;
	}
	auto stream = QDataStream(&result, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	stream << quint32(list.size());
	for (const auto &peerId : list) {
		stream << SerializePeerId(peerId);
	}
	return result;
}

[[nodiscard]] std::vector<PeerId> DeserializeExceptions(
		const QByteArray &serialized) {
	if (serialized.isEmpty()) {
		return {};
	}
	auto stream = QDataStream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto count = quint32();
	stream >> count;
	if (stream.status() != QDataStream::Ok) {
		return {};
	}
	auto result = std::vector<PeerId>();
	result.reserve(count);
	for (auto i = quint32(); i != count; ++i) {
		auto serializedPeerId = quint64();
		stream >> serializedPeerId;
		if (stream.status() != QDataStream::Ok) {
			return {};
		}
		result.push_back(DeserializePeerId(serializedPeerId));
	}
	return result;
}

void SendHistoryReadRequest(not_null<History*> history, MsgId tillId) {
	GhostReadForgetLocal(history, tillId);
	const auto peer = history->peer;
	const auto session = &peer->session();
	const auto api = &session->api();
	if (const auto channel = peer->asChannel()) {
		api->request(MTPchannels_ReadHistory(
			channel->inputChannel(),
			MTP_int(tillId)
		)).send();
	} else {
		api->request(MTPmessages_ReadHistory(
			peer->input(),
			MTP_int(tillId)
		)).done([=](const MTPmessages_AffectedMessages &result) {
			session->api().applyAffectedMessages(peer, result);
		}).send();
	}
}

} // namespace

bool GhostReadEnabled(not_null<Main::Session*> session) {
	return session->local().readPref<bool>(kEnabledPref);
}

void SetGhostReadEnabled(not_null<Main::Session*> session, bool enabled) {
	if (GhostReadEnabled(session) == enabled) {
		return;
	}
	session->local().writePref<bool>(kEnabledPref, enabled);
	Core::MarsgramSettingsChanged(session);
}

bool GhostReadOnAction(not_null<Main::Session*> session) {
	return session->local().readPref<bool>(kOnActionPref);
}

void SetGhostReadOnAction(not_null<Main::Session*> session, bool enabled) {
	if (GhostReadOnAction(session) == enabled) {
		return;
	}
	session->local().writePref<bool>(kOnActionPref, enabled);
	Core::MarsgramSettingsChanged(session);
}

std::vector<PeerId> GhostReadExceptions(not_null<Main::Session*> session) {
	return DeserializeExceptions(
		session->local().readPref<QByteArray>(kExceptionsPref));
}

void SetGhostReadExceptions(
		not_null<Main::Session*> session,
		const std::vector<PeerId> &peers) {
	session->local().writePref<QByteArray>(
		kExceptionsPref,
		SerializeExceptions(peers));
}

bool ShouldSendReadReceipt(not_null<PeerData*> peer) {
	const auto session = &peer->session();
	return !GhostReadEnabled(session)
		|| ranges::contains(GhostReadExceptions(session), peer->id);
}

void SendReadReceiptOnAction(not_null<Thread*> thread) {
	const auto peer = thread->peer();
	const auto session = &peer->session();
	if (ShouldSendReadReceipt(peer) || !GhostReadOnAction(session)) {
		return;
	}
	SendContentsReadRequest(thread);
	const auto api = &session->api();
	if (const auto topic = thread->asTopic()) {
		const auto tillId = topic->replies()->computeInboxReadTillFull();
		if (!IsServerMsgId(tillId)) {
			return;
		}
		api->request(MTPmessages_ReadDiscussion(
			peer->input(),
			MTP_int(topic->rootId()),
			MTP_int(tillId)
		)).send();
	} else if (const auto sublist = thread->asSublist()) {
		const auto parentChat = sublist->parentChat();
		const auto tillId = sublist->computeInboxReadTillFull();
		if (!parentChat || !IsServerMsgId(tillId)) {
			return;
		}
		api->request(MTPmessages_ReadSavedHistory(
			parentChat->input(),
			sublist->sublistPeer()->input(),
			MTP_int(tillId)
		)).send();
	} else if (const auto history = thread->asHistory()) {
		const auto tillId = history->inboxReadTillId();
		if (IsServerMsgId(tillId)) {
			SendHistoryReadRequest(history, tillId);
		}
	}
}

GhostReadSnapshot GhostReadBeforeLocalRead(not_null<History*> history) {
	if (ShouldSendReadReceipt(history->peer)
		|| !history->trackUnreadMessages()
		|| !history->unreadCountKnown()
		|| !history->inboxReadTillKnown()) {
		return {};
	}
	return {
		.till = history->inboxReadTillId(),
		.unread = history->unreadCount(),
		.valid = true,
	};
}

void GhostReadAfterLocalRead(
		not_null<History*> history,
		const GhostReadSnapshot &before) {
	if (!before.valid || !history->unreadCountKnown()) {
		return;
	}
	const auto till = history->inboxReadTillId();
	const auto unread = history->unreadCount();
	if (!IsServerMsgId(till)
		|| (till == before.till && unread == before.unread)) {
		return;
	}
	auto &state = LocalReads(&history->session());
	const auto existing = state.find(history->peer->id);
	const auto delta = (existing ? existing->delta : 0)
		+ (before.unread - unread);
	state.set(history->peer->id, {
		.till = std::max(till, existing ? existing->till : MsgId()),
		.delta = std::max(delta, 0),
		.updated = base::unixtime::now(),
	});
}

void GhostReadApplyToDialog(
		not_null<History*> history,
		int &unreadCount,
		MsgId &readTillId) {
	auto &state = LocalReads(&history->session());
	const auto existing = state.find(history->peer->id);
	if (!existing) {
		return;
	} else if (readTillId >= existing->till) {
		state.remove(history->peer->id);
		return;
	}
	unreadCount = std::max(unreadCount - existing->delta, 0);
	readTillId = existing->till;
}

void GhostReadServerRead(
		not_null<History*> history,
		MsgId tillId,
		std::optional<int> stillUnread) {
	auto &state = LocalReads(&history->session());
	const auto existing = state.find(history->peer->id);
	if (!existing) {
		return;
	} else if (tillId >= existing->till) {
		state.remove(history->peer->id);
	} else if (stillUnread && history->unreadCountKnown()) {
		auto updated = *existing;
		updated.delta = std::max(*stillUnread - history->unreadCount(), 0);
		state.set(history->peer->id, updated);
	}
}

void GhostReadForgetLocal(not_null<History*> history, MsgId tillId) {
	GhostReadServerRead(history, tillId, std::nullopt);
}

void GhostReadContentsLocally(not_null<HistoryItem*> item) {
	const auto mention = item->isUnreadMention();
	const auto reaction = item->hasUnreadReaction();
	const auto media = item->media();
	const auto listened = !mention
		&& item->isIncomingUnreadMedia()
		&& (!media || !media->ttlSeconds());
	if ((!mention && !listened && !reaction)
		|| !item->isRegular()) {
		return;
	}
	const auto history = item->history();
	if (ShouldSendReadReceipt(history->peer)) {
		return;
	}
	auto &state = LocalContentsFor(&history->session());
	const auto existing = state.find(history->peer->id, item->id);
	const auto now = base::unixtime::now();
	auto value = existing ? *existing : LocalContents{
		.topicRootId = item->topicRootId(),
		.sublistPeerId = item->sublistPeerId(),
	};
	value.mention = value.mention || mention;
	value.media = value.media || listened;
	if (reaction) {
		value.reactions = now;
	}
	value.updated = now;
	state.set(history->peer->id, item->id, value);
}

bool GhostReadMediaLocal(not_null<const HistoryItem*> item) {
	const auto history = item->history();
	const auto &state = LocalContentsFor(&history->session());
	const auto existing = state.find(history->peer->id, item->id);
	return existing && (existing->mention || existing->media);
}

bool GhostReadReactionsLocal(
		not_null<History*> history,
		MsgId msgId,
		const MTPMessageReactions *reactions) {
	auto &state = LocalContentsFor(&history->session());
	const auto peerId = history->peer->id;
	const auto existing = state.find(peerId, msgId);
	if (!existing || !existing->reactions || !reactions) {
		return false;
	}
	const auto &data = reactions->data();
	const auto last = LastUnreadReactionDate(*reactions);
	if (last && last <= existing->reactions) {
		return true;
	} else if (last || (!data.is_min() && data.vrecent_reactions())) {
		state.change(peerId, [&](MsgId id, LocalContents &entry) {
			if (id == msgId) {
				entry.forget(GhostReadContent::Reactions);
			}
		});
	}
	return false;
}

int GhostReadApplyToCount(
		not_null<Thread*> thread,
		GhostReadContent content,
		int count) {
	const auto history = thread->owningHistory();
	const auto filter = FilterFor(thread);
	auto &state = LocalContentsFor(&history->session());
	const auto local = state.count(history->peer->id, content, filter);
	if (!local) {
		return count;
	} else if (count >= local) {
		return count - local;
	}
	state.change(history->peer->id, [&](MsgId id, LocalContents &entry) {
		if (filter.contains(entry)) {
			entry.forget(content);
		}
	});
	return count;
}

int GhostReadApplySlice(
		not_null<Thread*> thread,
		GhostReadContent content,
		const base::flat_set<MsgId> &ids,
		MsgId afterId,
		MsgId tillId) {
	const auto history = thread->owningHistory();
	const auto filter = FilterFor(thread);
	auto &state = LocalContentsFor(&history->session());
	state.change(history->peer->id, [&](MsgId id, LocalContents &entry) {
		if (id > afterId
			&& id <= tillId
			&& entry.has(content)
			&& filter.contains(entry)
			&& !ids.contains(id)) {
			entry.forget(content);
		}
	});
	return state.count(history->peer->id, content, filter);
}

void GhostReadContentsServerRead(
		not_null<Main::Session*> session,
		PeerId channelId,
		const QVector<MTPint> &ids) {
	auto &state = LocalContentsFor(session);
	if (state.empty()) {
		return;
	}
	const auto forget = [&](PeerId peerId) {
		state.change(peerId, [&](MsgId id, LocalContents &entry) {
			if (ranges::contains(ids, id.bare, &MTPint::v)) {
				entry = {};
			}
		});
	};
	if (channelId) {
		forget(channelId);
		return;
	}
	auto peers = std::vector<PeerId>();
	for (const auto &[peerId, messages] : state.list()) {
		if (!peerIsChannel(peerId)) {
			peers.push_back(peerId);
		}
	}
	for (const auto peerId : peers) {
		forget(peerId);
	}
}

bool CanSendReadReceiptManually(not_null<History*> history) {
	return !ShouldSendReadReceipt(history->peer)
		&& history->lastServerMessageKnown()
		&& (history->lastServerMessage() != nullptr);
}

void SendReadReceiptManually(not_null<History*> history) {
	if (!CanSendReadReceiptManually(history)) {
		return;
	}
	SendContentsReadRequest(history);
	const auto last = history->lastServerMessage();
	const auto tillId = std::max(history->inboxReadTillId(), last->id);
	if (!IsServerMsgId(tillId)) {
		return;
	}
	history->owner().histories().readInboxTill(history, tillId);
	SendHistoryReadRequest(history, tillId);
}

} // namespace Data
