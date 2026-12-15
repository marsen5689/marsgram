#pragma once

#include "ui/widgets/popup_menu.h"

class HistoryItem;

namespace Window {
class SessionController;
} // namespace Window

namespace Main {
class Session;
} // namespace Main

namespace Menu {

void AddLocalBookmark(not_null<Ui::PopupMenu*> menu, not_null<HistoryItem*> item);
void ShowLocalBookmarks(not_null<Window::SessionController*> controller);

void AddMarsgramAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Main::Session*> session,
	const QString &key,
	base::unique_qptr<Ui::Menu::ItemBase> item);
void AddMarsgramAction(
	not_null<Ui::PopupMenu*> menu,
	not_null<Main::Session*> session,
	const QString &key,
	const QString &text,
	Fn<void()> callback,
	const style::icon *icon);

} // namespace Menu
