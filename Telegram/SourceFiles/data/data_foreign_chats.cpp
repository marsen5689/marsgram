/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_foreign_chats.h"

#include "base/unixtime.h"
#include "core/application.h"
#include "core/version.h"
#include "data/data_changes.h"
#include "data/data_chat_filters.h"
#include "data/data_histories.h"
#include "data/data_marsgram.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_smart_tabs.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "storage/serialize_peer.h"
#include "storage/storage_account.h"
#include "window/window_session_controller.h"

namespace Data {
namespace {

constexpr auto kListPref = "marsgram_foreign_chats_list"_cs;
constexpr auto kSerializeVersion = quint32(1);

struct Binding {
	uint64 source = 0;
	PeerId peerId = 0;
	TimeId added = 0;
	int peerVersion = 0;
	QByteArray peer;
	std::vector<FilterId> filters;
	std::vector<FilterId> pinned;
	std::unique_ptr<ForeignChat> entry;
};

class ForeignChatsState final {
public:
	explicit ForeignChatsState(not_null<Main::Session*> session);

	void start();

	[[nodiscard]] bool has(not_null<History*> history) const;
	[[nodiscard]] ForeignChat *lookup(not_null<History*> history) const;
	void add(not_null<History*> history);
	void remove(not_null<ForeignChat*> chat);
	[[nodiscard]] bool inFilter(
		not_null<const ForeignChat*> chat,
		FilterId filterId) const;
	void setInFilter(
		not_null<ForeignChat*> chat,
		FilterId filterId,
		bool in);
	[[nodiscard]] bool canPin(
		not_null<const ForeignChat*> chat,
		FilterId filterId) const;
	void setPinned(
		not_null<ForeignChat*> chat,
		FilterId filterId,
		bool pinned);
	void reapplyPinned(FilterId filterId);

private:
	[[nodiscard]] bool enabled() const;
	[[nodiscard]] int indexOf(not_null<const ForeignChat*> chat) const;
	[[nodiscard]] not_null<Dialogs::MainList*> listFor(
		FilterId filterId) const;
	[[nodiscard]] int pinnedLimit(FilterId filterId) const;
	void load();
	void save() const;
	void watchAccounts();
	void watchSource(not_null<Main::Session*> source);
	void resolve();
	void show(int index);
	void applyPinned(not_null<ForeignChat*> chat, FilterId filterId);
	void drop(not_null<Main::Account*> account);
	void clear();
	void filtersChanged();
	void refreshEntries();
	void nameChanged(
		not_null<ForeignChat*> chat,
		const base::flat_set<QChar> &oldLetters);

	const not_null<Main::Session*> _session;
	std::vector<Binding> _list;
	base::flat_map<not_null<Main::Session*>, rpl::lifetime> _sources;
	rpl::lifetime _accountsLifetime;
	rpl::lifetime _lifetime;

};

[[nodiscard]] Dialogs::Key KeyFor(not_null<ForeignChat*> chat) {
	return Dialogs::Key(static_cast<Dialogs::Entry*>(chat.get()));
}

[[nodiscard]] bool SameUnread(
		const Dialogs::UnreadState &a,
		const Dialogs::UnreadState &b) {
	return (a.messages == b.messages)
		&& (a.messagesMuted == b.messagesMuted)
		&& (a.chats == b.chats)
		&& (a.chatsMuted == b.chatsMuted)
		&& (a.marks == b.marks)
		&& (a.marksMuted == b.marksMuted)
		&& (a.reactions == b.reactions)
		&& (a.reactionsMuted == b.reactionsMuted)
		&& (a.mentions == b.mentions)
		&& (a.polls == b.polls)
		&& (a.pollsMuted == b.pollsMuted)
		&& (a.known == b.known);
}

[[nodiscard]] QByteArray SerializePeer(not_null<PeerData*> peer) {
	auto result = QByteArray();
	result.reserve(Serialize::peerSize(peer));
	auto stream = QDataStream(&result, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	Serialize::writePeer(stream, peer);
	return result;
}

[[nodiscard]] PeerData *ResolvePeer(
		not_null<Main::Session*> source,
		const Binding &binding) {
	const auto loaded = source->data().peerLoaded(binding.peerId);
	if ((loaded && loaded->isLoaded()) || binding.peer.isEmpty()) {
		return loaded;
	}
	auto stream = QDataStream(binding.peer);
	stream.setVersion(QDataStream::Qt_5_1);
	return Serialize::readPeer(source, binding.peerVersion, stream);
}

[[nodiscard]] Main::Session *FindSource(
		not_null<Main::Session*> target,
		uint64 uniqueId) {
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		const auto session = account->maybeSession();
		if (session
			&& (session != target)
			&& (session->uniqueId() == uniqueId)) {
			return session;
		}
	}
	return nullptr;
}

void WriteIds(QDataStream &stream, const std::vector<FilterId> &ids) {
	stream << quint32(ids.size());
	for (const auto id : ids) {
		stream << qint32(id);
	}
}

[[nodiscard]] std::vector<FilterId> ReadIds(QDataStream &stream) {
	auto count = quint32();
	stream >> count;
	auto result = std::vector<FilterId>();
	for (auto i = quint32(); i != count; ++i) {
		if (stream.status() != QDataStream::Ok) {
			break;
		}
		auto id = qint32();
		stream >> id;
		result.push_back(FilterId(id));
	}
	return result;
}

ForeignChatsState &Lookup(not_null<Main::Session*> session) {
	static auto states = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<ForeignChatsState>>();
	const auto i = states.find(session);
	if (i != end(states)) {
		return *i->second;
	}
	const auto raw = states.emplace(
		session,
		std::make_unique<ForeignChatsState>(session)).first->second.get();
	session->lifetime().add([=] {
		states.remove(session);
	});
	raw->start();
	return *raw;
}

ForeignChatsState::ForeignChatsState(not_null<Main::Session*> session)
: _session(session) {
}

void ForeignChatsState::start() {
	load();

	MarsgramFeatureValue(
		_session,
		MarsgramFeature::ForeignChats
	) | rpl::on_next([=](bool enabled) {
		if (enabled) {
			resolve();
		} else {
			clear();
		}
	}, _lifetime);

	Core::App().domain().accountsChanges(
	) | rpl::on_next([=] {
		watchAccounts();
	}, _lifetime);
	watchAccounts();

	_session->data().chatsFilters().changed(
	) | rpl::on_next([=] {
		filtersChanged();
	}, _lifetime);

	SmartTabsChanged(
		_session
	) | rpl::on_next([=] {
		refreshEntries();
	}, _lifetime);
}

bool ForeignChatsState::enabled() const {
	return MarsgramFeatureEnabled(_session, MarsgramFeature::ForeignChats);
}

int ForeignChatsState::indexOf(not_null<const ForeignChat*> chat) const {
	for (auto i = 0, count = int(_list.size()); i != count; ++i) {
		if (_list[i].entry.get() == chat.get()) {
			return i;
		}
	}
	return -1;
}

not_null<Dialogs::MainList*> ForeignChatsState::listFor(
		FilterId filterId) const {
	return filterId
		? _session->data().chatsFilters().chatsList(filterId)
		: _session->data().chatsList();
}

int ForeignChatsState::pinnedLimit(FilterId filterId) const {
	return filterId
		? _session->data().pinnedChatsLimit(filterId)
		: _session->data().pinnedChatsLimit((Folder*)nullptr);
}

void ForeignChatsState::load() {
	const auto serialized = _session->local().readPref<QByteArray>(
		kListPref);
	if (serialized.isEmpty()) {
		return;
	}
	auto stream = QDataStream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto version = quint32();
	auto count = quint32();
	stream >> version >> count;
	if (stream.status() != QDataStream::Ok
		|| version != kSerializeVersion) {
		return;
	}
	for (auto i = quint32(); i != count; ++i) {
		auto source = quint64();
		auto peerId = quint64();
		auto added = qint32();
		auto peerVersion = qint32();
		auto binding = Binding();
		stream >> source >> peerId >> added >> peerVersion >> binding.peer;
		binding.filters = ReadIds(stream);
		binding.pinned = ReadIds(stream);
		if (stream.status() != QDataStream::Ok) {
			_list.clear();
			return;
		}
		binding.source = source;
		binding.peerId = DeserializePeerId(peerId);
		binding.added = added;
		binding.peerVersion = peerVersion;
		_list.push_back(std::move(binding));
	}
}

void ForeignChatsState::save() const {
	auto result = QByteArray();
	{
		auto stream = QDataStream(&result, QIODevice::WriteOnly);
		stream.setVersion(QDataStream::Qt_5_1);
		stream << kSerializeVersion << quint32(_list.size());
		for (const auto &binding : _list) {
			stream
				<< quint64(binding.source)
				<< SerializePeerId(binding.peerId)
				<< qint32(binding.added)
				<< qint32(binding.peerVersion)
				<< binding.peer;
			WriteIds(stream, binding.filters);
			WriteIds(stream, binding.pinned);
		}
	}
	_session->local().writePref<QByteArray>(kListPref, result);
}

void ForeignChatsState::watchAccounts() {
	_accountsLifetime.destroy();
	const auto own = &_session->account();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		const auto raw = account.get();
		raw->sessionValue(
		) | rpl::on_next([=](Main::Session *session) {
			if (raw == own) {
				if (!session) {
					clear();
				}
			} else if (session) {
				resolve();
			} else {
				drop(raw);
			}
		}, _accountsLifetime);
	}
}

void ForeignChatsState::watchSource(not_null<Main::Session*> source) {
	if (_sources.contains(source)) {
		return;
	}
	auto &lifetime = _sources[source];

	source->changes().entryUpdates(
		EntryUpdate::Flag::Repaint
	) | rpl::on_next([=](const EntryUpdate &update) {
		const auto history = update.entry->asHistory();
		if (!history) {
			return;
		}
		for (const auto &binding : _list) {
			if (binding.entry
				&& (binding.entry->history().get() == history)) {
				binding.entry->sync();
				return;
			}
		}
	}, lifetime);

	source->changes().realtimeNameUpdates(
	) | rpl::on_next([=](const NameUpdate &update) {
		for (const auto &binding : _list) {
			if (binding.entry
				&& binding.entry->history()->peer == update.peer) {
				nameChanged(binding.entry.get(), update.oldFirstLetters);
				return;
			}
		}
	}, lifetime);

	source->downloaderTaskFinished(
	) | rpl::on_next([=] {
		for (const auto &binding : _list) {
			if (binding.entry
				&& (&binding.entry->history()->session() == source)
				&& binding.entry->inChatList()) {
				binding.entry->updateChatListEntryPostponed();
			}
		}
	}, lifetime);
}

void ForeignChatsState::resolve() {
	if (!enabled()) {
		return;
	}
	for (auto i = 0, count = int(_list.size()); i != count; ++i) {
		if (_list[i].entry) {
			continue;
		}
		const auto source = FindSource(_session, _list[i].source);
		const auto peer = source ? ResolvePeer(source, _list[i]) : nullptr;
		if (!peer) {
			continue;
		}
		const auto history = source->data().history(peer);
		_list[i].entry = std::make_unique<ForeignChat>(
			&_session->data(),
			history,
			_list[i].added);
		watchSource(source);
		show(i);
	}
}

void ForeignChatsState::show(int index) {
	const auto entry = _list[index].entry.get();
	const auto history = entry->history();
	entry->setShown(true);
	for (const auto filterId : _list[index].pinned) {
		applyPinned(entry, filterId);
	}
	if (!history->chatListMessageKnown()) {
		history->owner().histories().requestDialogEntry(history);
	}
}

void ForeignChatsState::applyPinned(
		not_null<ForeignChat*> chat,
		FilterId filterId) {
	if (!chat->inChatList(filterId) || chat->isPinnedDialog(filterId)) {
		return;
	}
	const auto pinned = listFor(filterId)->pinned();
	if (int(pinned->order().size()) < pinnedLimit(filterId)) {
		_session->data().setChatPinned(KeyFor(chat), filterId, true);
	}
}

void ForeignChatsState::drop(not_null<Main::Account*> account) {
	for (auto &binding : _list) {
		if (binding.entry
			&& (&binding.entry->history()->session().account() == account)) {
			binding.entry->setShown(false);
			binding.entry = nullptr;
		}
	}
	for (auto i = begin(_sources); i != end(_sources);) {
		if (&i->first->account() == account) {
			i = _sources.erase(i);
		} else {
			++i;
		}
	}
}

void ForeignChatsState::clear() {
	for (auto &binding : _list) {
		if (binding.entry) {
			binding.entry->setShown(false);
			binding.entry = nullptr;
		}
	}
	_sources.clear();
}

void ForeignChatsState::filtersChanged() {
	auto &filters = _session->data().chatsFilters();
	if (!filters.loaded()) {
		return;
	}
	const auto &list = filters.list();
	const auto exists = [&](FilterId id) {
		return ranges::contains(list, id, &ChatFilter::id);
	};
	auto changed = false;
	for (auto &binding : _list) {
		const auto entry = binding.entry.get();
		for (auto i = begin(binding.filters); i != end(binding.filters);) {
			const auto id = *i;
			if (exists(id)) {
				++i;
				continue;
			}
			if (entry && entry->inChatList(id)) {
				entry->removeFromChatList(id, filters.chatsList(id));
			}
			i = binding.filters.erase(i);
			changed = true;
		}
		const auto was = binding.pinned.size();
		binding.pinned.erase(
			ranges::remove_if(binding.pinned, [&](FilterId id) {
				return id && !exists(id);
			}),
			end(binding.pinned));
		changed |= (binding.pinned.size() != was);
	}
	if (changed) {
		save();
	}
	refreshEntries();
}

void ForeignChatsState::refreshEntries() {
	for (const auto &binding : _list) {
		const auto entry = binding.entry.get();
		if (entry && entry->inChatList()) {
			_session->data().refreshChatListEntry(KeyFor(entry));
			for (const auto filterId : binding.pinned) {
				applyPinned(entry, filterId);
			}
		}
	}
}

void ForeignChatsState::nameChanged(
		not_null<ForeignChat*> chat,
		const base::flat_set<QChar> &oldLetters) {
	const auto key = KeyFor(chat);
	const auto apply = [&](FilterId filterId) {
		if (chat->inChatList(filterId)) {
			listFor(filterId)->indexed()->entryNameChanged(
				filterId,
				key,
				oldLetters);
		}
	};
	apply(FilterId());
	for (const auto &filter : _session->data().chatsFilters().list()) {
		if (const auto id = filter.id()) {
			apply(id);
		}
	}
	for (const auto id : AllSmartTabFilterIds()) {
		apply(id);
	}
	chat->updateChatListEntry();
}

bool ForeignChatsState::has(not_null<History*> history) const {
	const auto source = history->session().uniqueId();
	const auto peerId = history->peer->id;
	return ranges::any_of(_list, [&](const Binding &binding) {
		return (binding.source == source) && (binding.peerId == peerId);
	});
}

ForeignChat *ForeignChatsState::lookup(not_null<History*> history) const {
	for (const auto &binding : _list) {
		if (binding.entry && (binding.entry->history() == history)) {
			return binding.entry.get();
		}
	}
	return nullptr;
}

void ForeignChatsState::add(not_null<History*> history) {
	if ((&history->session() == _session) || has(history)) {
		return;
	}
	auto binding = Binding();
	binding.source = history->session().uniqueId();
	binding.peerId = history->peer->id;
	binding.added = base::unixtime::now();
	binding.peerVersion = AppVersion;
	binding.peer = SerializePeer(history->peer);
	_list.push_back(std::move(binding));
	save();
	resolve();
}

void ForeignChatsState::remove(not_null<ForeignChat*> chat) {
	const auto index = indexOf(chat);
	if (index < 0) {
		return;
	}
	chat->setShown(false);
	_list.erase(begin(_list) + index);
	save();
}

bool ForeignChatsState::inFilter(
		not_null<const ForeignChat*> chat,
		FilterId filterId) const {
	const auto index = indexOf(chat);
	return (index >= 0) && ranges::contains(_list[index].filters, filterId);
}

void ForeignChatsState::setInFilter(
		not_null<ForeignChat*> chat,
		FilterId filterId,
		bool in) {
	const auto index = indexOf(chat);
	if (index < 0 || !filterId || IsSmartTabFilterId(filterId)) {
		return;
	}
	auto &binding = _list[index];
	const auto i = ranges::find(binding.filters, filterId);
	if (in == (i != end(binding.filters))) {
		return;
	} else if (in) {
		binding.filters.push_back(filterId);
	} else {
		binding.filters.erase(i);
		binding.pinned.erase(
			ranges::remove(binding.pinned, filterId),
			end(binding.pinned));
	}
	save();
	if (chat->inChatList()) {
		_session->data().refreshChatListEntry(KeyFor(chat));
	}
}

bool ForeignChatsState::canPin(
		not_null<const ForeignChat*> chat,
		FilterId filterId) const {
	const auto pinned = listFor(filterId)->pinned();
	return !IsSmartTabFilterId(filterId)
		&& chat->inChatList(filterId)
		&& (int(pinned->order().size()) < pinnedLimit(filterId));
}

void ForeignChatsState::setPinned(
		not_null<ForeignChat*> chat,
		FilterId filterId,
		bool pinned) {
	const auto index = indexOf(chat);
	if (index < 0
		|| IsSmartTabFilterId(filterId)
		|| !chat->inChatList(filterId)) {
		return;
	}
	auto &binding = _list[index];
	const auto i = ranges::find(binding.pinned, filterId);
	if (pinned && (i == end(binding.pinned))) {
		binding.pinned.push_back(filterId);
	} else if (!pinned && (i != end(binding.pinned))) {
		binding.pinned.erase(i);
	}
	save();
	_session->data().setChatPinned(KeyFor(chat), filterId, pinned);
}

void ForeignChatsState::reapplyPinned(FilterId filterId) {
	for (const auto &binding : _list) {
		if (binding.entry && ranges::contains(binding.pinned, filterId)) {
			applyPinned(binding.entry.get(), filterId);
		}
	}
}

} // namespace

ForeignChat::ForeignChat(
	not_null<Session*> owner,
	not_null<History*> history,
	TimeId added)
: Entry(owner, Type::ForeignChat)
, _history(history)
, _added(added) {
}

ForeignChat::~ForeignChat() {
	session().changes().entryRemoved(this);
}

TimeId ForeignChat::computeTimeId() const {
	const auto entry = static_cast<const Dialogs::Entry*>(_history.get());
	return std::max(entry->adjustedChatListTimeId(), _added);
}

void ForeignChat::setShown(bool shown) {
	if (_shown == shown) {
		return;
	}
	_shown = shown;
	if (shown) {
		_unreadState = _history->chatListUnreadState();
		setChatListTimeId(computeTimeId());
	} else {
		const auto key = Dialogs::Key(static_cast<Dialogs::Entry*>(this));
		for (const auto &window : session().windows()) {
			if (window->activeChatCurrent() == key) {
				window->setActiveChatEntry(Dialogs::RowDescriptor());
			}
		}
		updateChatListExistence();
	}
}

void ForeignChat::sync() {
	if (!_shown) {
		return;
	}
	const auto was = _unreadState;
	const auto now = _history->chatListUnreadState();
	const auto unreadChanged = !SameUnread(was, now);
	if (unreadChanged) {
		_unreadState = now;
		if (inChatList()) {
			notifyUnreadStateChange(was);
		}
	}
	const auto time = computeTimeId();
	if (time != chatListTimeId()) {
		setChatListTimeId(time);
	} else if (unreadChanged && inChatList()) {
		owner().refreshChatListEntry(
			Dialogs::Key(static_cast<Dialogs::Entry*>(this)));
	}
	updateChatListEntry();
}

int ForeignChat::fixedOnTopIndex() const {
	return 0;
}

bool ForeignChat::shouldBeInChatList() const {
	return _shown;
}

Dialogs::UnreadState ForeignChat::chatListUnreadState() const {
	return _unreadState;
}

Dialogs::BadgesState ForeignChat::chatListBadgesState() const {
	return _history->chatListBadgesState();
}

HistoryItem *ForeignChat::chatListMessage() const {
	return _history->chatListMessage();
}

bool ForeignChat::chatListMessageKnown() const {
	return _history->chatListMessageKnown();
}

const QString &ForeignChat::chatListName() const {
	return _history->chatListName();
}

const QString &ForeignChat::chatListNameSortKey() const {
	return _history->chatListNameSortKey();
}

int ForeignChat::chatListNameVersion() const {
	return _history->chatListNameVersion();
}

const base::flat_set<QString> &ForeignChat::chatListNameWords() const {
	return _history->chatListNameWords();
}

const base::flat_set<QChar> &ForeignChat::chatListFirstLetters() const {
	return _history->chatListFirstLetters();
}

void ForeignChat::chatListPreloadData() {
	_history->chatListPreloadData();
}

void ForeignChat::paintUserpic(
		Painter &p,
		Ui::PeerUserpicView &view,
		const Dialogs::Ui::PaintContext &context) const {
	_history->paintUserpic(p, view, context);
}

void StartForeignChats(not_null<Main::Session*> session) {
	Lookup(session);
}

std::vector<not_null<Main::Session*>> ForeignChatTargets(
		not_null<Main::Session*> source) {
	auto result = std::vector<not_null<Main::Session*>>();
	if (!MarsgramFeatureEnabled(source, MarsgramFeature::ForeignChats)) {
		return result;
	}
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		const auto session = account->maybeSession();
		if (session
			&& (session != source)
			&& MarsgramFeatureEnabled(
				session,
				MarsgramFeature::ForeignChats)) {
			result.push_back(session);
		}
	}
	return result;
}

bool HasForeignChat(
		not_null<Main::Session*> target,
		not_null<History*> history) {
	return Lookup(target).has(history);
}

void AddForeignChat(
		not_null<Main::Session*> target,
		not_null<History*> history) {
	Lookup(target).add(history);
}

void RemoveForeignChat(not_null<ForeignChat*> chat) {
	Lookup(&chat->session()).remove(chat);
}

ForeignChat *LookupForeignChat(
		not_null<Main::Session*> target,
		not_null<History*> history) {
	return Lookup(target).lookup(history);
}

bool ForeignChatInFilter(
		not_null<const ForeignChat*> chat,
		FilterId filterId) {
	return Lookup(&chat->session()).inFilter(chat, filterId);
}

void SetForeignChatInFilter(
		not_null<ForeignChat*> chat,
		FilterId filterId,
		bool in) {
	Lookup(&chat->session()).setInFilter(chat, filterId, in);
}

bool ForeignChatCanPin(
		not_null<const ForeignChat*> chat,
		FilterId filterId) {
	return Lookup(&chat->session()).canPin(chat, filterId);
}

void SetForeignChatPinned(
		not_null<ForeignChat*> chat,
		FilterId filterId,
		bool pinned) {
	Lookup(&chat->session()).setPinned(chat, filterId, pinned);
}

void ReapplyForeignChatsPinned(
		not_null<Main::Session*> session,
		FilterId filterId) {
	Lookup(session).reapplyPinned(filterId);
}

} // namespace Data
