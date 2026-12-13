#include "menu/menu_marsgram.h"

#include "data/data_marsgram_layout.h"
#include "ui/widgets/menu/menu.h"

namespace Menu {

void AddMarsgramAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<Main::Session*> session,
		const QString &key,
		base::unique_qptr<Ui::Menu::ItemBase> item) {
	const auto layout = Data::MarsgramLayout::Message;
	const auto order = Data::MarsgramOrderFor(session, layout);
	if (!order.shown(key)) {
		return;
	}
	if (order.keys == Data::DefaultMarsgramOrder(layout).keys) {
		menu->addAction(std::move(item));
		return;
	}
	const auto rank = order.keys.indexOf(key);
	const auto property = "marsgramAction";
	item->setProperty(property, key);
	auto position = 0;
	for (const auto &other : menu->items()) {
		if (order.keys.indexOf(other->property(property).toString()) > rank) {
			break;
		}
		++position;
	}
	menu->insertAction(position, std::move(item));
}

void AddMarsgramAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<Main::Session*> session,
		const QString &key,
		const QString &text,
		Fn<void()> callback,
		const style::icon *icon) {
	AddMarsgramAction(menu, session, key, base::make_unique_q<Ui::Menu::Action>(
		menu->menu(),
		menu->st().menu,
		text,
		std::move(callback),
		icon,
		icon));
}

} // namespace Menu
