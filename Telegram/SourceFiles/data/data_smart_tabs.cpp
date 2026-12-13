/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_smart_tabs.h"

#include "apiwrap.h"
#include "core/marsgram_settings.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_filters.h"
#include "data/data_folder.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "history/history_unread_things.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "ui/filter_icons.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace Data {
namespace {

constexpr auto kEnabledPref = "smart_tabs_enabled"_cs;
constexpr auto kListPref = "smart_tabs_list"_cs;
constexpr auto kArchivePref = "smart_tabs_archive"_cs;
constexpr auto kSerializeVersion = quint32(2);
constexpr auto kLabelsPref = "marsgram_chat_labels"_cs;
constexpr auto kFilterIdBase = FilterId(-1000);
constexpr auto kCount = int(SmartTab::kCount);

class SmartTabsState final {
public:
	explicit SmartTabsState(not_null<Main::Session*> session);
	std::vector<ChatLabel> labels;
	void labelsChanged();

	[[nodiscard]] bool enabled() const;
	void setEnabled(bool enabled);
	[[nodiscard]] bool includeArchive() const;
	void setIncludeArchive(bool include);
	[[nodiscard]] const std::vector<SmartTabSettings> &list() const;
	void setList(std::vector<SmartTabSettings> list);
	[[nodiscard]] const std::vector<FilterId> &activeIds() const;
	[[nodiscard]] rpl::producer<> changes() const;

private:
	void refreshActiveIds();
	void applyChanges();
	void refreshHistories();
	void refreshHistory(not_null<History*> history);

	const not_null<Main::Session*> _session;
	bool _enabled = true;
	bool _includeArchive = true;
	std::vector<SmartTabSettings> _list;
	std::vector<FilterId> _activeIds;
	rpl::event_stream<> _changes;
	rpl::lifetime _lifetime;

};

[[nodiscard]] std::vector<SmartTabSettings> DefaultList() {
	auto result = std::vector<SmartTabSettings>();
	result.reserve(kCount);
	for (auto i = 0; i != kCount; ++i) {
		const auto tab = SmartTab(i);
		result.push_back({
			.tab = tab,
			.icon = SmartTabDefaultIcon(tab),
			.enabled = true,
		});
	}
	return result;
}

[[nodiscard]] QByteArray SerializeList(
		const std::vector<SmartTabSettings> &list) {
	auto result = QByteArray();
	auto stream = QDataStream(&result, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	stream << kSerializeVersion << quint32(list.size());
	for (const auto &entry : list) {
		stream
			<< quint8(entry.tab)
			<< quint8(entry.icon)
			<< quint8(entry.enabled ? 1 : 0);
	}
	for (const auto &entry : list) {
		stream << quint8(entry.tab) << quint8(entry.sort)
			<< quint8(entry.ignoreMuted) << qint32(entry.label);
	}
	return result;
}

[[nodiscard]] std::vector<SmartTabSettings> DeserializeList(
		const QByteArray &serialized) {
	auto result = DefaultList();
	if (serialized.isEmpty()) {
		return result;
	}
	auto stream = QDataStream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto version = quint32();
	auto count = quint32();
	stream >> version >> count;
	if (stream.status() != QDataStream::Ok
		|| (version != 1 && version != kSerializeVersion)
		|| count > quint32(serialized.size() / 3)) {
		return result;
	}
	const auto maxIcon = quint8(Ui::FilterIcon::Edit);
	for (auto i = quint32(); i != count; ++i) {
		auto tab = quint8();
		auto icon = quint8();
		auto enabled = quint8();
		stream >> tab >> icon >> enabled;
		if (stream.status() != QDataStream::Ok) {
			return DefaultList();
		} else if (tab >= kCount || icon >= maxIcon) {
			continue;
		}
		auto &entry = result[tab];
		entry.icon = Ui::FilterIcon(icon);
		entry.enabled = (enabled != 0);
	}
	if (version >= 2) {
		for (auto i = quint32(); i != count; ++i) {
			auto tab = quint8(), sort = quint8(), muted = quint8();
			auto label = qint32();
			stream >> tab >> sort >> muted >> label;
			if (stream.status() != QDataStream::Ok) {
				return DefaultList();
			}
			if (tab < kCount && sort < quint8(SmartSort::Count)) {
				result[tab].sort = SmartSort(sort);
				result[tab].ignoreMuted = muted != 0;
				result[tab].label = label;
			}
		}
	}
	return result;
}

[[nodiscard]] bool IsGroup(not_null<PeerData*> peer) {
	if (peer->isChat()) {
		return true;
	} else if (const auto channel = peer->asChannel()) {
		return channel->isMegagroup()
			&& !channel->isMonoforum()
			&& !channel->isCommunity();
	}
	return false;
}

[[nodiscard]] bool IsPublicGroup(not_null<PeerData*> peer) {
	const auto channel = peer->asChannel();
	return channel && IsGroup(peer) && channel->isPublic();
}

[[nodiscard]] bool AmCreator(not_null<PeerData*> peer) {
	if (const auto chat = peer->asChat()) {
		return chat->amCreator();
	} else if (const auto channel = peer->asChannel()) {
		return channel->amCreator();
	}
	return false;
}

[[nodiscard]] bool AmAdmin(not_null<PeerData*> peer) {
	if (const auto chat = peer->asChat()) {
		return chat->hasAdminRights();
	} else if (const auto channel = peer->asChannel()) {
		return channel->hasAdminRights();
	}
	return false;
}

[[nodiscard]] bool Contains(SmartTab tab, not_null<History*> history) {
	const auto peer = history->peer;
	const auto user = peer->asUser();
	switch (tab) {
	case SmartTab::All: return true;
	case SmartTab::Unread: {
		const auto state = history->chatListBadgesState();
		return state.unread
			|| state.mention
			|| history->fakeUnreadWhileOpened();
	}
	case SmartTab::Personal:
		return user && !user->isBot() && !user->isInaccessible();
	case SmartTab::Channels: {
		const auto channel = peer->asChannel();
		return channel
			&& channel->isBroadcast()
			&& !channel->isCommunity();
	}
	case SmartTab::Bots: return user && user->isBot();
	case SmartTab::PrivateGroups:
		return IsGroup(peer) && !IsPublicGroup(peer);
	case SmartTab::PublicGroups: return IsPublicGroup(peer);
	case SmartTab::Groups: return IsGroup(peer);
	case SmartTab::Admin: return !AmCreator(peer) && AmAdmin(peer);
	case SmartTab::Owner: return AmCreator(peer);
	case SmartTab::Mentions: return history->unreadMentions().has();
	case SmartTab::LiveCalls: return (peer->groupCall() != nullptr);
	case SmartTab::Deleted: return user && user->isInaccessible();
	case SmartTab::kCount: break;
	}
	return false;
}

[[nodiscard]] SmartTabsState &Lookup(not_null<Main::Session*> session) {
	static auto states = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<SmartTabsState>>();
	auto i = states.find(session);
	if (i == end(states)) {
		i = states.emplace(
			session,
			std::make_unique<SmartTabsState>(session)).first;
		session->lifetime().add([=] {
			states.remove(session);
		});
	}
	return *i->second;
}

SmartTabsState::SmartTabsState(not_null<Main::Session*> session)
: _session(session)
, _enabled(session->local().readPref<bool>(kEnabledPref, true))
, _includeArchive(session->local().readPref<bool>(kArchivePref, true))
, _list(DeserializeList(session->local().readPref<QByteArray>(kListPref))) {
	const auto stored = QJsonDocument::fromJson(
		session->local().readPref<QByteArray>(kLabelsPref)).array();
	for (const auto &entry : stored) {
		const auto data = entry.toObject();
		auto label = ChatLabel{
			.id = data.value(u"id"_q).toInt(),
			.title = data.value(u"title"_q).toString(),
			.color = QColor(data.value(u"color"_q).toString()),
		};
		if (!label.color.isValid() || label.id <= 0 || label.title.isEmpty()) {
			continue;
		}
		for (const auto &id : data.value(u"peers"_q).toArray()) {
			label.peers.emplace(DeserializePeerId(id.toString().toULongLong()));
		}
		labels.push_back(std::move(label));
	}
	refreshActiveIds();

	using PeerFlag = PeerUpdate::Flag;
	_session->changes().peerUpdates(
		PeerFlag::Rights
		| PeerFlag::GroupCall
		| PeerFlag::Username
		| PeerFlag::Usernames
		| PeerFlag::IsBot
		| PeerFlag::Name
		| PeerFlag::ChannelAmIn
		| PeerFlag::Migration
		| PeerFlag::Notifications
	) | rpl::filter([=](const PeerUpdate &) {
		return !_activeIds.empty() || (_enabled && _list.front().sort != SmartSort::Date);
	}) | rpl::on_next([=](const PeerUpdate &update) {
		if (const auto history = _session->data().historyLoaded(
				update.peer)) {
			refreshHistory(history);
		}
	}, _lifetime);

	_session->changes().historyUpdates(
		HistoryUpdate::Flag::UnreadMentions | HistoryUpdate::Flag::UnreadView
	) | rpl::filter([=](const HistoryUpdate &) {
		return !_activeIds.empty() || (_enabled && _list.front().sort != SmartSort::Date);
	}) | rpl::on_next([=](const HistoryUpdate &update) {
		refreshHistory(update.history);
	}, _lifetime);
}

bool SmartTabsState::enabled() const {
	return _enabled;
}

void SmartTabsState::setEnabled(bool enabled) {
	if (_enabled == enabled) {
		return;
	}
	_enabled = enabled;
	_session->local().writePref<bool>(kEnabledPref, enabled);
	applyChanges();
	Core::MarsgramSettingsChanged(_session);
}

bool SmartTabsState::includeArchive() const {
	return _includeArchive;
}

void SmartTabsState::setIncludeArchive(bool include) {
	if (_includeArchive == include) {
		return;
	}
	_includeArchive = include;
	_session->local().writePref<bool>(kArchivePref, include);
	_changes.fire({});
	Core::MarsgramSettingsChanged(_session);
	if (!_activeIds.empty()) {
		refreshHistories();
		if (include) {
			_session->api().requestMoreDialogsIfNeeded();
		}
	}
}

const std::vector<SmartTabSettings> &SmartTabsState::list() const {
	return _list;
}

void SmartTabsState::setList(std::vector<SmartTabSettings> list) {
	_list = std::move(list);
	_session->local().writePref<QByteArray>(kListPref, SerializeList(_list));
	applyChanges();
	Core::MarsgramSettingsChanged(_session);
}

const std::vector<FilterId> &SmartTabsState::activeIds() const {
	return _activeIds;
}

rpl::producer<> SmartTabsState::changes() const {
	return _changes.events();
}

void SmartTabsState::refreshActiveIds() {
	_activeIds.clear();
	if (!_enabled) {
		return;
	}
	for (const auto &entry : _list) {
		if (entry.enabled && entry.tab != SmartTab::All) {
			_activeIds.push_back(SmartTabFilterId(entry.tab));
		}
	}
}

void SmartTabsState::applyChanges() {
	const auto was = _activeIds;
	refreshActiveIds();
	const auto data = &_session->data();
	const auto filters = &data->chatsFilters();
	data->chatsList()->indexed()->resortByDate();
	if (const auto folder = data->folderLoaded(Folder::kId)) {
		folder->chatsList()->indexed()->resortByDate();
	}
	for (const auto id : _activeIds) {
		filters->chatsList(id)->indexed()->resortByDate();
	}
	_changes.fire({});
	data->chatsListChanged(nullptr);
	for (const auto id : was) {
		if (ranges::contains(_activeIds, id)) {
			continue;
		}
		const auto list = filters->chatsList(id);
		auto entries = std::vector<not_null<Dialogs::Entry*>>();
		for (const auto &row : list->indexed()->all()) {
			entries.push_back(row->entry());
		}
		for (const auto &entry : entries) {
			entry->removeFromChatList(id, list);
		}
	}
	if (!_activeIds.empty()) {
		refreshHistories();
		if (_includeArchive) {
			_session->api().requestMoreDialogsIfNeeded();
		}
	}
}

void SmartTabsState::refreshHistories() {
	const auto data = &_session->data();
	auto histories = std::vector<not_null<History*>>();
	const auto collect = [&](not_null<Dialogs::MainList*> list) {
		for (const auto &row : list->indexed()->all()) {
			if (const auto history = row->entry()->asHistory()) {
				histories.push_back(history);
			}
		}
	};
	collect(data->chatsList());
	if (const auto folder = data->folderLoaded(Folder::kId)) {
		collect(folder->chatsList());
	}
	for (const auto &history : histories) {
		refreshHistory(history);
	}
}

void SmartTabsState::refreshHistory(not_null<History*> history) {
	if (history->inChatList()) {
		_session->data().refreshChatListEntry(history);
	}
}

} // namespace

void SmartTabsState::labelsChanged() {
	for (auto &entry : _list) {
		if (entry.label && !ranges::contains(labels, entry.label, &ChatLabel::id)) {
			entry.label = 0;
		}
	}
	_session->local().writePref<QByteArray>(kListPref, SerializeList(_list));
	_changes.fire({});
	refreshHistories();
}

const std::vector<ChatLabel> &ChatLabels(not_null<Main::Session*> session) {
	return Lookup(session).labels;
}

void SetChatLabels(not_null<Main::Session*> session, std::vector<ChatLabel> labels) {
	auto &state = Lookup(session);
	auto array = QJsonArray();
	auto affected = base::flat_set<PeerId>();
	for (const auto &label : state.labels) {
		for (const auto id : label.peers) {
			affected.emplace(id);
		}
	}
	for (const auto &label : labels) {
		auto ids = QJsonArray();
		for (const auto id : label.peers) {
			ids.append(QString::number(SerializePeerId(id)));
			affected.emplace(id);
		}
		array.append(QJsonObject{
			{ u"id"_q, label.id },
			{ u"title"_q, label.title },
			{ u"color"_q, label.color.name() },
			{ u"peers"_q, ids },
		});
	}
	session->local().writePref<QByteArray>(
		kLabelsPref, QJsonDocument(array).toJson(QJsonDocument::Compact));
	state.labels = std::move(labels);
	state.labelsChanged();
	for (const auto id : affected) {
		if (const auto history = session->data().historyLoaded(id)) {
			history->updateChatListEntry();
		}
	}
}

SmartTabSettings SmartOrder(not_null<Main::Session*> session, FilterId filter) {
	if (filter && !IsSmartTabFilterId(filter)) {
		return {};
	}
	const auto &state = Lookup(session);
	return state.enabled()
		? state.list().at(filter ? kFilterIdBase - filter : 0)
		: SmartTabSettings();
}

bool SmartTabsEnabled(not_null<Main::Session*> session) {
	return Lookup(session).enabled();
}

void SetSmartTabsEnabled(not_null<Main::Session*> session, bool enabled) {
	Lookup(session).setEnabled(enabled);
}

bool SmartTabsIncludeArchive(not_null<Main::Session*> session) {
	return Lookup(session).includeArchive();
}

void SetSmartTabsIncludeArchive(
		not_null<Main::Session*> session,
		bool include) {
	Lookup(session).setIncludeArchive(include);
}

std::vector<SmartTabSettings> SmartTabsList(
		not_null<Main::Session*> session) {
	return Lookup(session).list();
}

void SetSmartTabsList(
		not_null<Main::Session*> session,
		std::vector<SmartTabSettings> list) {
	Lookup(session).setList(std::move(list));
}

rpl::producer<> SmartTabsChanged(not_null<Main::Session*> session) {
	return Lookup(session).changes();
}

FilterId SmartTabFilterId(SmartTab tab) {
	return (tab == SmartTab::All) ? FilterId() : (kFilterIdBase - int(tab));
}

bool IsSmartTabFilterId(FilterId id) {
	return (id < kFilterIdBase) && (id > kFilterIdBase - kCount);
}

const std::vector<FilterId> &ActiveSmartTabFilterIds(
		not_null<Main::Session*> session) {
	return Lookup(session).activeIds();
}

std::vector<FilterId> AllSmartTabFilterIds() {
	auto result = std::vector<FilterId>();
	result.reserve(kCount - 1);
	for (auto i = 1; i != kCount; ++i) {
		result.push_back(SmartTabFilterId(SmartTab(i)));
	}
	return result;
}

bool SmartTabContains(
		FilterId id,
		not_null<History*> history,
		bool ignoreFolder) {
	if (!IsSmartTabFilterId(id)) {
		return false;
	} else if (!ignoreFolder) {
		if (!history->folderKnown()) {
			return false;
		} else if (history->folder()
			&& !Lookup(&history->session()).includeArchive()) {
			return false;
		}
	}
	const auto &state = Lookup(&history->session());
	const auto label = state.list().at(kFilterIdBase - id).label;
	if (label) {
		const auto i = ranges::find(state.labels, label, &ChatLabel::id);
		if (i == end(state.labels) || !i->peers.contains(history->peer->id)) {
			return false;
		}
	}
	return Contains(SmartTab(kFilterIdBase - id), history);
}

QString SmartTabTitle(SmartTab tab) {
	switch (tab) {
	case SmartTab::All: return tr::lng_smart_tabs_all(tr::now);
	case SmartTab::Unread: return tr::lng_smart_tabs_unread(tr::now);
	case SmartTab::Personal: return tr::lng_smart_tabs_personal(tr::now);
	case SmartTab::Channels: return tr::lng_smart_tabs_channels(tr::now);
	case SmartTab::Bots: return tr::lng_smart_tabs_bots(tr::now);
	case SmartTab::PrivateGroups:
		return tr::lng_smart_tabs_private_groups(tr::now);
	case SmartTab::PublicGroups:
		return tr::lng_smart_tabs_public_groups(tr::now);
	case SmartTab::Groups: return tr::lng_smart_tabs_groups(tr::now);
	case SmartTab::Admin: return tr::lng_smart_tabs_admin(tr::now);
	case SmartTab::Owner: return tr::lng_smart_tabs_owner(tr::now);
	case SmartTab::Mentions: return tr::lng_smart_tabs_mentions(tr::now);
	case SmartTab::LiveCalls: return tr::lng_smart_tabs_live(tr::now);
	case SmartTab::Deleted: return tr::lng_smart_tabs_deleted(tr::now);
	case SmartTab::kCount: break;
	}
	return QString();
}

Ui::FilterIcon SmartTabDefaultIcon(SmartTab tab) {
	using Icon = Ui::FilterIcon;
	switch (tab) {
	case SmartTab::All: return Icon::All;
	case SmartTab::Unread: return Icon::Unread;
	case SmartTab::Personal: return Icon::Private;
	case SmartTab::Channels: return Icon::Channels;
	case SmartTab::Bots: return Icon::Bots;
	case SmartTab::PrivateGroups: return Icon::Mask;
	case SmartTab::PublicGroups: return Icon::Travel;
	case SmartTab::Groups: return Icon::Groups;
	case SmartTab::Admin: return Icon::Favorite;
	case SmartTab::Owner: return Icon::Crown;
	case SmartTab::Mentions: return Icon::Like;
	case SmartTab::LiveCalls: return Icon::Party;
	case SmartTab::Deleted: return Icon::Custom;
	case SmartTab::kCount: break;
	}
	return Icon::All;
}

} // namespace Data
