/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class History;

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

struct SmartTabSettings {
	SmartTab tab = SmartTab::All;
	Ui::FilterIcon icon = {};
	bool enabled = true;
};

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
