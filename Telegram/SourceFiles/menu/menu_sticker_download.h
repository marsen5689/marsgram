/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_file_origin.h"

class DocumentData;

namespace style {
namespace internal {
class Icon;
} // namespace internal
using icon = internal::Icon;
} // namespace style

namespace ChatHelpers {
class Show;
} // namespace ChatHelpers

namespace Ui::Menu {
struct MenuCallback;
} // namespace Ui::Menu

namespace Menu {

void AddDownloadStickerAction(
	const Ui::Menu::MenuCallback &addAction,
	std::shared_ptr<ChatHelpers::Show> show,
	not_null<DocumentData*> document,
	Data::FileOrigin origin = {},
	const style::icon *icon = nullptr);

} // namespace Menu
