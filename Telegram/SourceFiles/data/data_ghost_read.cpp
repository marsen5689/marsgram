/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_ghost_read.h"

#include "apiwrap.h"
#include "base/unixtime.h"
#include "data/data_channel.h"
#include "data/data_forum_topic.h"
#include "data/data_histories.h"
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
	session->local().writePref<bool>(kEnabledPref, enabled);
}

bool GhostReadOnAction(not_null<Main::Session*> session) {
	return session->local().readPref<bool>(kOnActionPref);
}

void SetGhostReadOnAction(not_null<Main::Session*> session, bool enabled) {
	session->local().writePref<bool>(kOnActionPref, enabled);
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

bool CanSendReadReceiptManually(not_null<History*> history) {
	return !ShouldSendReadReceipt(history->peer)
		&& history->lastServerMessageKnown()
		&& (history->lastServerMessage() != nullptr);
}

void SendReadReceiptManually(not_null<History*> history) {
	if (!CanSendReadReceiptManually(history)) {
		return;
	}
	const auto last = history->lastServerMessage();
	const auto tillId = std::max(history->inboxReadTillId(), last->id);
	if (!IsServerMsgId(tillId)) {
		return;
	}
	history->owner().histories().readInboxTill(history, tillId);
	SendHistoryReadRequest(history, tillId);
}

} // namespace Data
