/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_file_origin.h"

class DocumentData;
class PhotoData;

namespace style {
struct ComposeIcons;
} // namespace style

namespace Data {
enum class MarsgramFeature : uchar;
} // namespace Data

namespace Ui::Menu {
struct MenuCallback;
} // namespace Ui::Menu

namespace ChatHelpers {

class Show;

struct SendConfirmPreviewArgs {
	std::shared_ptr<Show> show;
	Data::FileOrigin origin;
	DocumentData *document = nullptr;
	PhotoData *photo = nullptr;
	Data::MarsgramFeature feature = {};
	Fn<void(const Ui::Menu::MenuCallback &)> fillMenu;
	Fn<void()> quickSend;
	Fn<void()> onClosed;
};

bool ShowSendConfirmPreview(SendConfirmPreviewArgs &&args);

void FillStickerConfirmExtraActions(
	const Ui::Menu::MenuCallback &addAction,
	std::shared_ptr<Show> show,
	not_null<DocumentData*> document,
	Fn<void()> openSet = nullptr,
	uint64 recentSetId = 0,
	const style::ComposeIcons *iconsOverride = nullptr);

} // namespace ChatHelpers
