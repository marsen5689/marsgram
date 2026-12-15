#include "menu/menu_marsgram.h"

#include "data/data_marsgram_layout.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/menu/menu.h"
#include "window/window_session_controller.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

namespace Menu {
namespace {

constexpr auto kBookmarks = "marsgram_bookmarks"_cs;

[[nodiscard]] std::vector<FullMsgId> Bookmarks(Main::Session &session) {
	auto stream = QDataStream(session.local().readPref<QByteArray>(kBookmarks));
	stream.setVersion(QDataStream::Qt_5_1);
	auto result = std::vector<FullMsgId>();
	while (!stream.atEnd()) {
		quint64 peer = 0;
		qint64 msg = 0;
		stream >> peer >> msg;
		if (stream.status() != QDataStream::Ok || !peer || msg <= 0) {
			break;
		}
		result.emplace_back(DeserializePeerId(peer), MsgId(msg));
	}
	return result;
}

void SetBookmark(Main::Session &session, FullMsgId id, bool add) {
	auto list = Bookmarks(session);
	list.erase(ranges::remove(list, id), end(list));
	if (add) {
		list.insert(begin(list), id);
	}
	auto bytes = QByteArray();
	auto stream = QDataStream(&bytes, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	for (const auto &entry : list) {
		stream << SerializePeerId(entry.peer) << qint64(entry.msg.bare);
	}
	session.local().writePref<QByteArray>(kBookmarks, bytes);
}

void BookmarksBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	box->setTitle(tr::lng_marsgram_bookmarks());
	const auto session = &controller->session();
	const auto list = Bookmarks(*session);
	const auto parent = box->verticalLayout();
	if (list.empty()) {
		parent->add(object_ptr<Ui::FlatLabel>(
			parent, tr::lng_marsgram_no_bookmarks(), st::boxLabel), st::boxRowPadding);
	}
	for (const auto id : list) {
		const auto peer = session->data().peer(id.peer);
		const auto title = peer->name() + u"  #"_q + QString::number(id.msg.bare);
		const auto row = parent->add(object_ptr<Ui::SettingsButton>(
			parent, rpl::single(title), st::settingsButtonNoIcon));
		row->setClickedCallback([=] {
			box->closeBox();
			controller->showPeerHistory(id.peer, Window::SectionShow::Way::ClearStack, id.msg);
		});
		row->setContextMenuPolicy(Qt::CustomContextMenu);
		QObject::connect(row, &QWidget::customContextMenuRequested, row, [=](QPoint pos) {
			const auto menu = new Ui::PopupMenu(row);
			menu->addAction(tr::lng_marsgram_unbookmark(tr::now), crl::guard(row, [=] {
				SetBookmark(*session, id, false);
				box->closeBox();
			}));
			menu->popup(row->mapToGlobal(pos));
		});
	}
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

} // namespace

void ShowLocalBookmarks(not_null<Window::SessionController*> controller) {
	controller->show(Box(BookmarksBox, controller));
}

void AddLocalBookmark(not_null<Ui::PopupMenu*> menu, not_null<HistoryItem*> item) {
	if (!item->isRegular() || item->isLocal() || item->isEphemeral()
		|| item->ttlDestroyAt() || item->id.bare <= 0) {
		return;
	}
	const auto session = &item->history()->session();
	const auto id = item->fullId();
	const auto saved = ranges::contains(Bookmarks(*session), id);
	menu->addAction(saved
		? tr::lng_marsgram_unbookmark(tr::now)
		: tr::lng_marsgram_bookmark(tr::now), [=] {
		SetBookmark(*session, id, !saved);
	}, saved ? &st::menuIconUnfave : &st::menuIconFave);
}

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
