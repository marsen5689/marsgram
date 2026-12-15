#include "settings/sections/settings_marsgram_layout.h"

#include "base/platform/base_platform_info.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/vertical_layout_reorder.h"
#include "styles/style_chat.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"

namespace Settings {
namespace {

using Layout = Data::MarsgramLayout;

struct LayoutItem {
	QString title;
	const style::icon *icon;
};

[[nodiscard]] std::vector<LayoutItem> Items(Layout layout) {
	switch (layout) {
	case Layout::Message:
		return {
			{ tr::lng_context_reply_msg(tr::now), &st::menuIconReply },
			{ tr::lng_context_edit_msg(tr::now), &st::menuIconEdit },
			{ tr::lng_context_pin_msg(tr::now), &st::menuIconPin },
			{ tr::lng_context_copy_text(tr::now), &st::menuIconCopy },
			{ tr::lng_context_translate(tr::now), &st::menuIconTranslate },
			{ tr::lng_context_translate_ai(tr::now), &st::menuIconEmojiObjects },
			{ tr::lng_context_copy_message_link(tr::now), &st::menuIconLink },
			{ tr::lng_context_forward_msg(tr::now), &st::menuIconForward },
			{ tr::lng_context_delete_msg(tr::now), &st::menuIconDelete },
			{ tr::lng_context_report_msg(tr::now), &st::menuIconReport },
			{ tr::lng_context_select_msg(tr::now), &st::menuIconSelect },
		};
	case Layout::Chat:
		return {
			{ tr::lng_context_new_window(tr::now), &st::menuIconNewWindow },
			{ tr::lng_archived_add(tr::now), &st::menuIconArchive },
			{ tr::lng_context_pin_to_top(tr::now), &st::menuIconPin },
			{ tr::lng_context_view_profile(tr::now), &st::menuIconProfile },
			{ tr::lng_context_mute(tr::now), &st::menuIconMute },
			{ tr::lng_context_mark_unread(tr::now), &st::menuIconMarkUnread },
			{ tr::lng_context_send_read_receipt(tr::now), &st::menuIconStealth },
			{ tr::lng_filters_menu_add(tr::now), &st::menuIconAddToFolder },
			{ tr::lng_marsgram_foreign_add(tr::now), &st::menuIconAddAccount },
			{ tr::lng_profile_block_user(tr::now), &st::menuIconBlock },
			{ tr::lng_profile_clear_history(tr::now), &st::menuIconClear },
			{ tr::lng_profile_delete_conversation(tr::now), &st::menuIconDelete },
			{ tr::lng_profile_leave_group(tr::now), &st::menuIconLeave },
		};
	case Layout::Header:
		return {
			{ tr::lng_shortcuts_search(tr::now), &st::topBarSearch.icon },
			{ tr::lng_profile_action_short_call(tr::now), &st::topBarCall.icon },
			{ tr::lng_call_start_video(tr::now), &st::topBarMarsgramVideo.icon },
			{ tr::lng_group_call_title(tr::now), &st::topBarGroupCall.icon },
			{ tr::lng_marsgram_open_split(tr::now), &st::topBarMarsgramSplit.icon },
			{ tr::lng_settings_section_info(tr::now), &st::topBarInfo.icon },
		};
	case Layout::MainMenu:
		return {
			{ tr::lng_marsgram_update_install(tr::now), &st::menuIconDownload },
			{ tr::lng_menu_my_profile(tr::now), &st::menuIconProfile },
			{ tr::lng_smart_tabs_bots(tr::now), &st::menuIconBot },
			{ tr::lng_create_group_title(tr::now), &st::menuIconGroups },
			{ tr::lng_create_channel_title(tr::now), &st::menuIconChannel },
			{ tr::lng_menu_contacts(tr::now), &st::menuIconUserShow },
			{ tr::lng_menu_calls(tr::now), &st::menuIconPhone },
			{ tr::lng_saved_messages(tr::now), &st::menuIconSavedMessages },
			{ tr::lng_wallet_menu(tr::now), &st::walletMenuIcon },
			{ tr::lng_menu_news(tr::now), &st::menuIconNews },
			{ tr::lng_marsgram_title(tr::now), &st::menuIconExperimental },
		};
	case Layout::Private:
	case Layout::Groups:
	case Layout::Channels:
	case Layout::Bots:
	case Layout::Topics:
		return {
			{ tr::lng_manage_peer_administrators(tr::now), &st::menuIconAdmin },
			{ tr::lng_manage_peer_members(tr::now), &st::menuIconGroups },
			{ tr::lng_manage_peer_recent_actions(tr::now), &st::menuIconGroupLog },
			{ tr::lng_stats_title(tr::now), &st::menuIconStats },
			{ tr::lng_profile_block_bot(tr::now), &st::historyMultipanelSettingsStopBot },
			{ tr::lng_media_type_photos(tr::now), &st::menuIconPhoto },
			{ tr::lng_media_type_videos(tr::now), &st::historyMultipanelSettingsVideo },
			{ tr::lng_media_type_files(tr::now), &st::menuIconFile },
			{ tr::lng_all_music(tr::now), &st::menuIconSoundOn },
			{ tr::lng_all_links(tr::now), &st::menuIconLink },
			{ tr::lng_all_voice(tr::now), &st::historyMultipanelSettingsVoice },
			{ tr::lng_media_type_gifs(tr::now), &st::menuIconGif },
		};
	case Layout::Count: break;
	}
	Unexpected("Layout in Items.");
}

} // namespace

void MarsgramLayoutBox(
		not_null<Ui::GenericBox*> box,
		not_null<Main::Session*> session,
		Layout layout,
		const QString &title) {
	box->setTitle(rpl::single(title));
	box->setWidth(st::boxWideWidth);
	const auto defaults = Data::DefaultMarsgramOrder(layout);
	const auto items = Items(layout);
	Expects(defaults.keys.size() == int(items.size()));
	const auto order = box->lifetime().make_state<Data::MarsgramOrder>(
		Data::MarsgramOrderFor(session, layout));
	const auto updateIndex = (Platform::IsWindowsStoreBuild()
		&& layout == Layout::MainMenu)
		? order->keys.indexOf(u"update"_q)
		: -1;
	if (updateIndex >= 0) {
		order->keys.removeAt(updateIndex);
	}
	const auto container = box->verticalLayout();
	container->add(object_ptr<Ui::FlatLabel>(
		container,
		tr::lng_marsgram_layout_hint(),
		st::boxLabel), st::boxRowPadding);
	const auto preview = container->add(object_ptr<Ui::FlatLabel>(
		container,
		st::boxLabel), st::boxRowPadding);
	const auto refresh = [=] {
		auto visible = QStringList();
		for (const auto &key : order->keys) {
			if (order->shown(key)) {
				visible.push_back(items.at(defaults.keys.indexOf(key)).title);
			}
		}
		preview->setText(visible.isEmpty()
			? tr::lng_marsgram_layout_empty(tr::now)
			: visible.join(u"  ·  "_q));
	};
	refresh();
	const auto rows = container->add(object_ptr<Ui::VerticalLayout>(container));
	auto handles = std::vector<Ui::RpWidget*>();
	for (const auto &key : order->keys) {
		const auto &item = items.at(defaults.keys.indexOf(key));
		const auto button = rows->add(object_ptr<Ui::SettingsButton>(
			rows,
			rpl::single(item.title),
			st::settingsButton));
		const auto slot = st::settingsButton.padding.left()
			- st::settingsButton.iconLeft;
		auto padding = st::settingsButton.padding;
		padding.setLeft(padding.left() + slot);
		button->setPaddingOverride(padding);
		const auto glyph = Ui::CreateChild<Ui::RpWidget>(button);
		glyph->setAttribute(Qt::WA_TransparentForMouseEvents);
		glyph->paintRequest() | rpl::on_next([=, icon = item.icon] {
			auto p = QPainter(glyph);
			icon->paintInCenter(p, glyph->rect());
		}, glyph->lifetime());
		button->toggleOn(rpl::single(order->shown(key)));
		button->toggledChanges() | rpl::on_next([=](bool shown) {
			order->hidden.removeAll(key);
			if (!shown) {
				order->hidden.push_back(key);
			}
			refresh();
		}, button->lifetime());
		const auto handle = Ui::CreateChild<Ui::AbstractButton>(button);
		handles.push_back(handle);
		handle->setCursor(Qt::SizeVerCursor);
		button->sizeValue() | rpl::on_next([=](QSize size) {
			const auto left = st::settingsButton.padding.left();
			handle->resize(left, size.height());
			handle->moveToLeft(0, 0, size.width());
			glyph->resize(slot, size.height());
			glyph->moveToLeft(left, 0, size.width());
		}, handle->lifetime());
		handle->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(handle);
			st::menuIconReorder.paint(
				p,
				st::settingsButton.iconLeft,
				(handle->height() - st::menuIconReorder.height()) / 2,
				handle->width());
		}, handle->lifetime());
	}
	using Reorder = Ui::VerticalLayoutReorder;
	const auto reorder = rows->lifetime().make_state<Reorder>(rows);
	reorder->setMouseEventProxy([=](int i) -> not_null<Ui::RpWidget*> {
		return handles[i];
	});
	reorder->updates() | rpl::on_next([=](Reorder::Single change) {
		if (change.state == Reorder::State::Applied) {
			order->keys.move(change.oldPosition, change.newPosition);
			refresh();
		}
	}, rows->lifetime());
	reorder->start();
	box->addButton(tr::lng_settings_save(), [=] {
		auto saved = *order;
		if (updateIndex >= 0) {
			saved.keys.insert(updateIndex, u"update"_q);
		}
		Data::SetMarsgramOrder(session, layout, saved);
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	box->addLeftButton(tr::lng_background_reset_default(), [=] {
		Data::SetMarsgramOrder(session, layout, defaults);
		box->closeBox();
	});
}

} // namespace Settings
