/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Data {
enum class SmartTab : uchar;
} // namespace Data

namespace Ui {
class RpWidget;
enum class FilterIcon : uchar;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Dialogs {

not_null<Ui::RpWidget*> AddSmartTabsStrip(
	not_null<Ui::RpWidget*> parent,
	not_null<Window::SessionController*> controller,
	Fn<void(FilterId)> choose,
	Fn<void()> showSettings);

[[nodiscard]] not_null<const style::icon*> SmartTabIcon(
	Data::SmartTab tab,
	Ui::FilterIcon chosen);

} // namespace Dialogs
