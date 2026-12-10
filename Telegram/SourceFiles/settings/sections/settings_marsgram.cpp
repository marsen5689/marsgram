/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "settings/sections/settings_marsgram.h"

#include "boxes/filters/smart_tabs_box.h"
#include "boxes/peer_list_box.h"
#include "boxes/peer_list_controllers.h"
#include "core/marsgram_updater.h"
#include "data/data_forced_notify.h"
#include "data/data_ghost_read.h"
#include "data/data_marsgram.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_smart_tabs.h"
#include "history/history.h"
#include "history/view/history_view_multipanel_bar.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "settings/sections/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common_session.h"
#include "storage/localstorage.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

namespace Settings {
namespace {

using namespace Builder;
using Feature = Data::MarsgramFeature;

struct FeatureToggleArgs {
	Feature feature = {};
	QString id;
	rpl::producer<QString> title;
	const style::icon *icon = nullptr;
	QStringList keywords;
	rpl::producer<bool> shown;
};

class GhostReadExceptionsController final : public ChatsListBoxController {
public:
	GhostReadExceptionsController(
		not_null<Main::Session*> session,
		std::vector<not_null<PeerData*>> selected);

	Main::Session &session() const override;
	void rowClicked(not_null<PeerListRow*> row) override;

protected:
	void prepareViewHook() override;
	std::unique_ptr<Row> createRow(not_null<History*> history) override;

private:
	const not_null<Main::Session*> _session;
	std::vector<not_null<PeerData*>> _selected;

};

class ForcedNotifyAddController final : public ChatsListBoxController {
public:
	ForcedNotifyAddController(
		not_null<Main::Session*> session,
		Fn<void(not_null<PeerData*>)> done);

	Main::Session &session() const override;
	void rowClicked(not_null<PeerListRow*> row) override;

protected:
	void prepareViewHook() override;
	std::unique_ptr<Row> createRow(not_null<History*> history) override;

private:
	const not_null<Main::Session*> _session;
	const Fn<void(not_null<PeerData*>)> _done;

};

class ForcedNotifyController final : public PeerListController {
public:
	explicit ForcedNotifyController(not_null<Main::Session*> session);

	Main::Session &session() const override;
	void prepare() override;
	void rowClicked(not_null<PeerListRow*> row) override;
	void rowRightActionClicked(not_null<PeerListRow*> row) override;
	void loadMoreRows() override;

private:
	void refreshRows();

	const not_null<Main::Session*> _session;

};

class Marsgram : public Section<Marsgram> {
public:
	Marsgram(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void setupContent();

};

GhostReadExceptionsController::GhostReadExceptionsController(
	not_null<Main::Session*> session,
	std::vector<not_null<PeerData*>> selected)
: ChatsListBoxController(session)
, _session(session)
, _selected(std::move(selected)) {
}

Main::Session &GhostReadExceptionsController::session() const {
	return *_session;
}

void GhostReadExceptionsController::rowClicked(not_null<PeerListRow*> row) {
	delegate()->peerListSetRowChecked(row, !row->checked());
}

void GhostReadExceptionsController::prepareViewHook() {
	delegate()->peerListSetTitle(tr::lng_settings_ghost_read_exceptions());
	delegate()->peerListAddSelectedPeers(base::take(_selected));
}

auto GhostReadExceptionsController::createRow(not_null<History*> history)
-> std::unique_ptr<Row> {
	const auto peer = history->peer;
	if (peer->isSelf() || peer->isRepliesChat() || peer->isVerifyCodes()) {
		return nullptr;
	}
	return std::make_unique<Row>(history);
}

void EditGhostReadExceptions(
		not_null<Window::SessionController*> window,
		Fn<void(int)> saved) {
	const auto session = &window->session();
	const auto ids = Data::GhostReadExceptions(session);
	auto loaded = std::vector<not_null<PeerData*>>();
	auto unknown = std::vector<PeerId>();
	for (const auto &id : ids) {
		if (const auto peer = session->data().peerLoaded(id)) {
			loaded.push_back(peer);
		} else {
			unknown.push_back(id);
		}
	}
	auto controller = std::make_unique<GhostReadExceptionsController>(
		session,
		std::move(loaded));
	auto initBox = [=](not_null<PeerListBox*> box) {
		box->addButton(tr::lng_settings_save(), [=] {
			auto result = unknown;
			for (const auto &peer : box->collectSelectedRows()) {
				result.push_back(peer->id);
			}
			Data::SetGhostReadExceptions(session, result);
			saved(int(result.size()));
			box->closeBox();
		});
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	};
	window->show(
		Box<PeerListBox>(std::move(controller), std::move(initBox)));
}

ForcedNotifyAddController::ForcedNotifyAddController(
	not_null<Main::Session*> session,
	Fn<void(not_null<PeerData*>)> done)
: ChatsListBoxController(session)
, _session(session)
, _done(std::move(done)) {
}

Main::Session &ForcedNotifyAddController::session() const {
	return *_session;
}

void ForcedNotifyAddController::rowClicked(not_null<PeerListRow*> row) {
	const auto onstack = _done;
	onstack(row->peer());
}

void ForcedNotifyAddController::prepareViewHook() {
	delegate()->peerListSetTitle(tr::lng_marsgram_notify_add());
}

auto ForcedNotifyAddController::createRow(not_null<History*> history)
-> std::unique_ptr<Row> {
	const auto peer = history->peer;
	if (peer->isSelf()
		|| peer->isRepliesChat()
		|| peer->isVerifyCodes()
		|| Data::ForcedNotifyHasPeer(peer)) {
		return nullptr;
	}
	return std::make_unique<Row>(history);
}

ForcedNotifyController::ForcedNotifyController(
	not_null<Main::Session*> session)
: _session(session) {
}

Main::Session &ForcedNotifyController::session() const {
	return *_session;
}

void ForcedNotifyController::prepare() {
	refreshRows();

	Data::ForcedNotifyPeersChanged(
		_session
	) | rpl::on_next([=] {
		refreshRows();
	}, lifetime());
}

void ForcedNotifyController::rowClicked(not_null<PeerListRow*> row) {
}

void ForcedNotifyController::rowRightActionClicked(
		not_null<PeerListRow*> row) {
	Data::SetForcedNotifyPeer(row->peer(), false);
}

void ForcedNotifyController::loadMoreRows() {
}

void ForcedNotifyController::refreshRows() {
	const auto &list = Data::ForcedNotifyPeers(_session);
	auto changed = false;
	for (auto i = delegate()->peerListFullRowsCount(); i != 0;) {
		const auto row = delegate()->peerListRowAt(--i);
		if (!ranges::contains(list, row->peer()->id)) {
			delegate()->peerListRemoveRow(row);
			changed = true;
		}
	}
	for (const auto &peerId : list) {
		if (delegate()->peerListFindRow(peerId.value)) {
			continue;
		}
		const auto peer = _session->data().peerLoaded(peerId);
		if (!peer) {
			continue;
		}
		auto row = std::make_unique<PeerListRowWithLink>(
			not_null<PeerData*>(peer));
		row->setActionLink(tr::lng_notification_exceptions_remove(tr::now));
		delegate()->peerListAppendRow(std::move(row));
		changed = true;
	}
	if (changed) {
		delegate()->peerListRefreshRows();
	}
}

void SetupForcedNotifyList(
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> window) {
	const auto session = &window->session();
	const auto add = AddButtonWithIcon(
		container,
		tr::lng_marsgram_notify_add(),
		st::settingsButtonActive,
		{ &st::menuIconInviteSettings });

	auto controller = std::make_unique<ForcedNotifyController>(session);
	controller->setStyleOverrides(&st::settingsBlockedList);
	const auto content = container->add(
		object_ptr<PeerListContent>(container, controller.get()));

	struct State {
		std::unique_ptr<ForcedNotifyController> controller;
		std::unique_ptr<PeerListContentDelegateSimple> delegate;
	};
	const auto state = content->lifetime().make_state<State>();
	state->controller = std::move(controller);
	state->delegate = std::make_unique<PeerListContentDelegateSimple>();

	state->delegate->setContent(content);
	state->controller->setDelegate(state->delegate.get());

	add->setClickedCallback([=] {
		const auto box = std::make_shared<base::weak_qptr<Ui::BoxContent>>();
		const auto done = [=](not_null<PeerData*> peer) {
			Data::SetForcedNotifyPeer(peer, true);
			if (*box) {
				(*box)->closeBox();
			}
		};
		auto controller = std::make_unique<ForcedNotifyAddController>(
			session,
			crl::guard(content, done));
		auto initBox = [=](not_null<PeerListBox*> box) {
			box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
		};
		*box = window->show(
			Box<PeerListBox>(std::move(controller), std::move(initBox)));
	});
}

void SetupRecentChatsSize(
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> window) {
	const auto session = &window->session();
	const auto min = Data::kRecentChatsPhotoSizeMin;
	const auto max = Data::kRecentChatsPhotoSizeMax;
	const auto percent = [](int size) {
		const auto value = (size * 100.) / Data::kRecentChatsPhotoSizeDefault;
		return QString::number(int(base::SafeRound(value))) + '%';
	};

	container->add(
		object_ptr<Ui::FlatLabel>(
			container,
			tr::lng_marsgram_recent_size(),
			st::boxLabel),
		st::settingsScalePadding);
	auto sliderWithLabel = MakeSliderWithLabel(
		container,
		st::settingsScale,
		st::settingsScaleLabel,
		st::normalFont->spacew * 2,
		st::settingsScaleLabel.style.font->width(percent(max)),
		true);
	const auto slider = sliderWithLabel.slider;
	const auto label = sliderWithLabel.label;
	container->add(
		std::move(sliderWithLabel.widget),
		st::settingsScalePadding);
	slider->setAccessibleName(tr::lng_marsgram_recent_size(tr::now));
	label->setText(percent(Data::RecentChatsPhotoSize(session)));

	slider->setPseudoDiscrete(
		max - min + 1,
		[=](int index) { return min + index; },
		Data::RecentChatsPhotoSize(session),
		[=](int size) {
			label->setText(percent(size));
			Data::SetRecentChatsPhotoSize(session, size);
		});
}

Ui::SettingsButton *AddFeatureToggle(
		SectionBuilder &builder,
		FeatureToggleArgs &&args) {
	const auto session = builder.session();
	const auto feature = args.feature;
	const auto button = builder.addButton({
		.id = std::move(args.id),
		.title = std::move(args.title),
		.icon = { args.icon },
		.toggled = Data::MarsgramFeatureValue(session, feature),
		.keywords = std::move(args.keywords),
		.shown = std::move(args.shown),
	});
	if (button) {
		button->toggledChanges(
		) | rpl::on_next([=](bool toggled) {
			Data::SetMarsgramFeatureEnabled(session, feature, toggled);
		}, button->lifetime());
	}
	return button;
}

void BuildGhostReadSection(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto session = builder.session();
	const auto shown = std::make_shared<rpl::variable<bool>>(
		Data::GhostReadEnabled(session));

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"marsgram/ghost_read"_q,
		.title = tr::lng_settings_ghost_read_title(),
		.keywords = { u"read"_q, u"ghost"_q, u"receipts"_q },
	});

	const auto enabled = builder.addButton({
		.id = u"marsgram/ghost_read_enabled"_q,
		.title = tr::lng_settings_ghost_read_enable(),
		.icon = { &st::menuIconStealth },
		.toggled = rpl::single(Data::GhostReadEnabled(session)),
		.keywords = { u"read"_q, u"ghost"_q, u"receipts"_q },
	});
	if (enabled) {
		enabled->toggledChanges(
		) | rpl::on_next([=](bool toggled) {
			Data::SetGhostReadEnabled(session, toggled);
			*shown = toggled;
		}, enabled->lifetime());
	}

	builder.scope([&] {
		const auto onAction = builder.addButton({
			.id = u"marsgram/ghost_read_on_action"_q,
			.title = tr::lng_settings_ghost_read_on_action(),
			.icon = { &st::menuIconShowInChat },
			.toggled = rpl::single(Data::GhostReadOnAction(session)),
			.keywords = { u"read"_q, u"action"_q },
		});
		if (onAction) {
			onAction->toggledChanges(
			) | rpl::on_next([=](bool toggled) {
				Data::SetGhostReadOnAction(session, toggled);
			}, onAction->lifetime());
		}

		const auto count = std::make_shared<rpl::variable<int>>(
			int(Data::GhostReadExceptions(session).size()));
		builder.addButton({
			.id = u"marsgram/ghost_read_exceptions"_q,
			.title = tr::lng_settings_ghost_read_exceptions(),
			.icon = { &st::menuIconGroups },
			.label = count->value() | rpl::map([](int value) {
				return value ? QString::number(value) : QString();
			}),
			.onClick = [=] {
				EditGhostReadExceptions(controller, [=](int value) {
					*count = value;
				});
			},
			.keywords = { u"read"_q, u"exceptions"_q },
		});
	}, shown->value());

	builder.addSkip();
	builder.addDividerText(tr::lng_settings_ghost_read_about());
}

void BuildNotificationsSection(SectionBuilder &builder) {
	const auto session = builder.session();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"marsgram/notify"_q,
		.title = tr::lng_marsgram_notify_title(),
		.keywords = { u"notifications"_q, u"desktop"_q },
	});

	AddFeatureToggle(builder, {
		.feature = Feature::ForcedNotify,
		.id = u"marsgram/notify_enabled"_q,
		.title = tr::lng_marsgram_notify_enable(),
		.icon = &st::menuIconSelect,
		.keywords = { u"notifications"_q, u"selected"_q, u"always"_q },
	});
	builder.scope([&] {
		AddFeatureToggle(builder, {
			.feature = Feature::ForcedNotifySound,
			.id = u"marsgram/notify_sound"_q,
			.title = tr::lng_marsgram_notify_sound(),
			.icon = &st::menuIconSoundOn,
			.keywords = { u"notifications"_q, u"sound"_q },
		});
		builder.add([](const WidgetContext &ctx) {
			SetupForcedNotifyList(ctx.container, ctx.controller);
			return SectionBuilder::WidgetToAdd{};
		}, [] {
			return SearchEntry{
				.id = u"marsgram/notify_add"_q,
				.title = tr::lng_marsgram_notify_add(tr::now),
				.keywords = { u"notifications"_q, u"add"_q, u"chat"_q },
			};
		});
	}, Data::MarsgramFeatureValue(session, Feature::ForcedNotify));

	builder.addSkip();
	builder.addDividerText(tr::lng_marsgram_notify_about());
}

void BuildChatsListSection(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto session = builder.session();
	const auto smartTabsEnabled = [=] {
		return rpl::single(
			rpl::empty
		) | rpl::then(
			Data::SmartTabsChanged(session)
		) | rpl::map([=] {
			return Data::SmartTabsEnabled(session);
		}) | rpl::distinct_until_changed();
	};

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"marsgram/chats"_q,
		.title = tr::lng_marsgram_chats_title(),
		.keywords = { u"chats"_q, u"list"_q },
	});

	const auto smartTabs = builder.addButton({
		.id = u"marsgram/smart_tabs"_q,
		.title = tr::lng_smart_tabs_title(),
		.icon = { &st::menuIconChats },
		.toggled = smartTabsEnabled(),
		.keywords = { u"tabs"_q, u"sort"_q, u"smart"_q },
	});
	if (smartTabs) {
		smartTabs->toggledChanges(
		) | rpl::on_next([=](bool toggled) {
			Data::SetSmartTabsEnabled(session, toggled);
		}, smartTabs->lifetime());
	}
	builder.addButton({
		.id = u"marsgram/smart_tabs_settings"_q,
		.title = tr::lng_smart_tabs_settings(),
		.icon = { &st::menuIconShowAll },
		.onClick = [=] {
			controller->show(Box(SmartTabsBox, controller));
		},
		.keywords = { u"tabs"_q, u"sort"_q, u"smart"_q },
		.shown = smartTabsEnabled(),
	});

	AddFeatureToggle(builder, {
		.feature = Feature::RecentChatsBar,
		.id = u"marsgram/recent_chats"_q,
		.title = tr::lng_marsgram_recent_chats(),
		.icon = &st::menuIconProfile,
		.keywords = { u"recent"_q, u"chats"_q, u"bar"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::RecentChatsBadges,
		.id = u"marsgram/recent_badges"_q,
		.title = tr::lng_marsgram_recent_badges(),
		.icon = &st::menuIconMarkUnread,
		.keywords = { u"recent"_q, u"badges"_q, u"unread"_q },
		.shown = Data::MarsgramFeatureValue(
			session,
			Feature::RecentChatsBar),
	});
	builder.scope([&] {
		builder.add([](const WidgetContext &ctx) {
			SetupRecentChatsSize(ctx.container, ctx.controller);
			return SectionBuilder::WidgetToAdd{};
		}, [] {
			return SearchEntry{
				.id = u"marsgram/recent_size"_q,
				.title = tr::lng_marsgram_recent_size(tr::now),
				.keywords = { u"recent"_q, u"size"_q, u"userpic"_q },
			};
		});
	}, Data::MarsgramFeatureValue(session, Feature::RecentChatsBar));
	AddFeatureToggle(builder, {
		.feature = Feature::FoldersUserpic,
		.id = u"marsgram/folders_userpic"_q,
		.title = tr::lng_marsgram_folders_userpic(),
		.icon = &st::menuIconSavedMessages,
		.keywords = { u"folders"_q, u"userpic"_q, u"saved"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::HoverPreview,
		.id = u"marsgram/hover_preview"_q,
		.title = tr::lng_marsgram_hover_preview(),
		.icon = &st::menuIconShowInChat,
		.keywords = { u"preview"_q, u"hover"_q, u"userpic"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::ForeignChats,
		.id = u"marsgram/foreign_chats"_q,
		.title = tr::lng_marsgram_foreign_chats(),
		.icon = &st::menuIconAddAccount,
		.keywords = { u"account"_q, u"chats"_q, u"another"_q },
	});

	builder.addSkip();
	builder.addDividerText(tr::lng_marsgram_chats_about());
}

void BuildMessagesSection(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"marsgram/messages"_q,
		.title = tr::lng_marsgram_messages_title(),
		.keywords = { u"messages"_q, u"chat"_q },
	});

	const auto aiTranslate = AddFeatureToggle(builder, {
		.feature = Feature::AiTranslate,
		.id = u"marsgram/ai_translate"_q,
		.title = tr::lng_marsgram_ai_translate(),
		.icon = &st::menuIconTranslate,
		.keywords = { u"translate"_q, u"ai"_q },
	});
	if (aiTranslate) {
		aiTranslate->toggledChanges(
		) | rpl::on_next([=] {
			controller->widget()->update();
		}, aiTranslate->lifetime());
	}
	AddFeatureToggle(builder, {
		.feature = Feature::JumpToStart,
		.id = u"marsgram/jump_to_start"_q,
		.title = tr::lng_marsgram_jump_to_start(),
		.icon = &st::menuIconJumpToStart,
		.keywords = { u"jump"_q, u"start"_q, u"first"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::InstantForward,
		.id = u"marsgram/instant_forward"_q,
		.title = tr::lng_marsgram_instant_forward(),
		.icon = &st::menuIconForward,
		.keywords = { u"forward"_q, u"instant"_q, u"share"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::ForwardsCount,
		.id = u"marsgram/forwards_count"_q,
		.title = tr::lng_marsgram_forwards_count(),
		.icon = &st::menuIconShare,
		.keywords = { u"forwards"_q, u"reposts"_q, u"count"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::ProfileId,
		.id = u"marsgram/profile_id"_q,
		.title = tr::lng_marsgram_profile_id(),
		.icon = &st::menuIconInfo,
		.keywords = { u"id"_q, u"profile"_q, u"peer"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::CollectiblePrices,
		.id = u"marsgram/collectible_prices"_q,
		.title = tr::lng_marsgram_collectible_prices(),
		.icon = &st::menuIconFragment,
		.keywords = {
			u"nft"_q,
			u"fragment"_q,
			u"price"_q,
			u"collectible"_q,
			u"username"_q,
			u"phone"_q,
			u"888"_q,
		},
	});
	AddFeatureToggle(builder, {
		.feature = Feature::RatingUsd,
		.id = u"marsgram/rating_usd"_q,
		.title = tr::lng_marsgram_rating_usd(),
		.icon = &st::menuIconEarn,
		.keywords = {
			u"rating"_q,
			u"stars"_q,
			u"usd"_q,
			u"dollar"_q,
			u"spent"_q,
		},
	});
	AddFeatureToggle(builder, {
		.feature = Feature::MultiChat,
		.id = u"marsgram/multi_chat"_q,
		.title = tr::lng_marsgram_multi_chat(),
		.icon = &st::menuIconNewWindow,
		.keywords = { u"split"_q, u"multi"_q, u"chat"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::LastseenSeconds,
		.id = u"marsgram/lastseen_seconds"_q,
		.title = tr::lng_marsgram_lastseen_seconds(),
		.icon = &st::menuIconTimer,
		.keywords = { u"lastseen"_q, u"online"_q, u"seconds"_q, u"time"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::StickerConfirmPreview,
		.id = u"marsgram/sticker_confirm_preview"_q,
		.title = tr::lng_marsgram_sticker_confirm_preview(),
		.icon = &st::menuIconStickers,
		.keywords = { u"sticker"_q, u"preview"_q, u"confirm"_q, u"send"_q },
	});
	AddFeatureToggle(builder, {
		.feature = Feature::GifConfirmPreview,
		.id = u"marsgram/gif_confirm_preview"_q,
		.title = tr::lng_marsgram_gif_confirm_preview(),
		.icon = &st::menuIconGif,
		.keywords = { u"gif"_q, u"preview"_q, u"confirm"_q, u"send"_q },
	});
	builder.addButton({
		.id = u"marsgram/multipanel"_q,
		.title = tr::lng_marsgram_multipanel_title(),
		.icon = { &st::menuIconShowAll },
		.onClick = [=] {
			controller->show(Box(
				HistoryView::MultipanelSettingsBox,
				controller));
		},
		.keywords = { u"multipanel"_q, u"panel"_q, u"media"_q, u"chat"_q },
	});

	builder.addSkip();
	builder.addDividerText(tr::lng_marsgram_messages_about());
}

void BuildUpdatesSection(SectionBuilder &builder) {
	using State = Core::MarsgramUpdateState;
	using Type = State::Type;

	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"marsgram/updates"_q,
		.title = tr::lng_marsgram_updates_title(),
		.keywords = { u"update"_q, u"version"_q, u"github"_q },
	});

	const auto current = Core::MarsgramCurrentBuild();
	const auto automatic = builder.addButton({
		.id = u"marsgram/updates_auto"_q,
		.title = tr::lng_marsgram_updates_auto(),
		.icon = { &st::menuIconRestore },
		.toggled = rpl::single(cAutoUpdate()),
		.keywords = { u"update"_q, u"check"_q },
		.shown = rpl::single(current > 0),
	});
	if (automatic) {
		automatic->toggledChanges(
		) | rpl::filter([](bool toggled) {
			return (toggled != cAutoUpdate());
		}) | rpl::on_next([](bool toggled) {
			cSetAutoUpdate(toggled);
			Local::writeSettings();
			Core::MarsgramUpdaterEnabledChanged();
		}, automatic->lifetime());
	}

	const auto installable = [](const State &state) {
		return (state.type == Type::Available) && state.canInstall;
	};
	const auto state = std::make_shared<rpl::variable<State>>(
		Core::MarsgramUpdateStateValue());
	builder.addButton({
		.id = u"marsgram/updates_check"_q,
		.title = state->value() | rpl::map([=](const State &state) {
			return (state.type == Type::Downloading)
				? tr::lng_marsgram_update_downloading()
				: installable(state)
				? tr::lng_marsgram_update_install()
				: tr::lng_marsgram_update_check();
		}) | rpl::flatten_latest(),
		.icon = { &st::menuIconDownload },
		.label = state->value() | rpl::map([](
				const State &state) -> QString {
			switch (state.type) {
			case Type::None: return QString();
			case Type::Checking:
				return tr::lng_marsgram_update_checking(tr::now);
			case Type::Latest:
				return tr::lng_marsgram_update_latest(tr::now);
			case Type::Available:
				return tr::lng_marsgram_update_build(
					tr::now,
					lt_version,
					QString::number(state.build));
			case Type::Downloading:
				return QString::number(state.percent) + '%';
			case Type::Failed:
				return tr::lng_marsgram_update_failed(tr::now);
			}
			Unexpected("Type in Core::MarsgramUpdateState.");
		}),
		.onClick = [=] {
			if (installable(state->current())) {
				Core::MarsgramUpdaterInstall();
			} else {
				Core::MarsgramUpdaterCheck();
			}
		},
		.keywords = { u"update"_q, u"check"_q, u"download"_q },
	});

	builder.addSkip();
	builder.addDividerText((current > 0)
		? tr::lng_marsgram_updates_about(
			lt_version,
			rpl::single(QString::number(current)))
		: tr::lng_marsgram_updates_about_local());
}

const auto kMeta = BuildHelper({
	.id = Marsgram::Id(),
	.parentId = MainId(),
	.title = &tr::lng_marsgram_title,
	.icon = &st::menuIconExperimental,
}, [](SectionBuilder &builder) {
	BuildGhostReadSection(builder);
	BuildNotificationsSection(builder);
	BuildChatsListSection(builder);
	BuildMessagesSection(builder);
	BuildUpdatesSection(builder);
});

const SectionBuildMethod kMarsgramSection = kMeta.build;

Marsgram::Marsgram(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

rpl::producer<QString> Marsgram::title() {
	return tr::lng_marsgram_title();
}

void Marsgram::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMarsgramSection);
	Ui::ResizeFitChild(this, content);
}

} // namespace

Type MarsgramId() {
	return Marsgram::Id();
}

} // namespace Settings
