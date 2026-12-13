/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_set.h"
#include <QtGui/QColor>

class History;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Ui {
enum class FilterIcon : uchar;
} // namespace Ui

namespace Data {

enum class SmartTab : uchar {
	All,
	Unread,
	Personal,
	Channels,
	Bots,
	PrivateGroups,
	PublicGroups,
	Groups,
	Admin,
	Owner,
	Mentions,
	LiveCalls,
	Deleted,

	kCount,
};

enum class SmartSort : uchar {
	Date,
	UnreadCount,
	Name,
	UnreadFirst,
	Count,
};

struct SmartTabSettings {
	SmartTab tab = SmartTab::All;
	Ui::FilterIcon icon = {};
	bool enabled = true;
	SmartSort sort = SmartSort::Date;
	bool ignoreMuted = false;
	int label = 0;
};

struct ChatLabel {
	int id = 0;
	QString title;
	QColor color;
	base::flat_set<PeerId> peers;
};

[[nodiscard]] const std::vector<ChatLabel> &ChatLabels(
	not_null<Main::Session*> session);
void SetChatLabels(not_null<Main::Session*> session, std::vector<ChatLabel> labels);
[[nodiscard]] SmartTabSettings SmartOrder(
	not_null<Main::Session*> session,
	FilterId filter);

[[nodiscard]] bool SmartTabsEnabled(not_null<Main::Session*> session);
void SetSmartTabsEnabled(not_null<Main::Session*> session, bool enabled);

[[nodiscard]] bool SmartTabsIncludeArchive(not_null<Main::Session*> session);
void SetSmartTabsIncludeArchive(
	not_null<Main::Session*> session,
	bool include);

[[nodiscard]] std::vector<SmartTabSettings> SmartTabsList(
	not_null<Main::Session*> session);
void SetSmartTabsList(
	not_null<Main::Session*> session,
	std::vector<SmartTabSettings> list);

[[nodiscard]] rpl::producer<> SmartTabsChanged(
	not_null<Main::Session*> session);

[[nodiscard]] FilterId SmartTabFilterId(SmartTab tab);
[[nodiscard]] bool IsSmartTabFilterId(FilterId id);
[[nodiscard]] const std::vector<FilterId> &ActiveSmartTabFilterIds(
	not_null<Main::Session*> session);
[[nodiscard]] std::vector<FilterId> AllSmartTabFilterIds();
[[nodiscard]] bool SmartTabContains(
	FilterId id,
	not_null<History*> history,
	bool ignoreFolder = false);

[[nodiscard]] QString SmartTabTitle(SmartTab tab);
[[nodiscard]] Ui::FilterIcon SmartTabDefaultIcon(SmartTab tab);

} // namespace Data
