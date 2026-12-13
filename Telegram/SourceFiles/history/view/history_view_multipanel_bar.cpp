/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "history/view/history_view_multipanel_bar.h"

#include "api/api_blocked_peers.h"
#include "apiwrap.h"
#include "boxes/peers/edit_participants_box.h"
#include "core/application.h"
#include "core/marsgram_settings.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_forum_topic.h"
#include "data/data_marsgram_layout.h"
#include "data/data_peer.h"
#include "data/data_saved_sublist.h"
#include "data/data_user.h"
#include "history/admin_log/history_admin_log_section.h"
#include "history/history.h"
#include "info/info_controller.h"
#include "info/info_memento.h"
#include "info/media/info_media_buttons.h"
#include "info/profile/info_profile_values.h"
#include "info/statistics/info_statistics_widget.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings/sections/settings_marsgram_layout.h"
#include "storage/storage_account.h"
#include "storage/storage_shared_media.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/shadow.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_chat.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtCore/QJsonObject>

#include <QtGui/QtEvents>

namespace HistoryView {
namespace {

enum class ChatType : uchar {
	Private,
	Groups,
	Channels,
	Bots,
	Topics,

	kCount,
};

enum class ButtonType : uchar {
	Admins,
	Members,
	RecentActions,
	Statistics,
	StopBot,
	Photos,
	Videos,
	Files,
	Music,
	Links,
	Voice,
	Gifs,

	kCount,
};

constexpr auto kChatTypesCount = int(ChatType::kCount);
constexpr auto kButtonTypesCount = int(ButtonType::kCount);
constexpr auto kFirstMediaButton = int(ButtonType::Photos);
constexpr auto kMediaCount = kButtonTypesCount - kFirstMediaButton;
constexpr auto kEnabledPref = "marsgram_multipanel"_cs;

static_assert(kButtonTypesCount == 12);
static_assert(kMediaCount == 7);

[[nodiscard]] Data::MarsgramLayout PanelLayout(ChatType type) {
	using Layout = Data::MarsgramLayout;
	static_assert(int(Layout::Count) - int(Layout::Private) == kChatTypesCount);
	return Layout(int(Layout::Private) + int(type));
}

class MultipanelState final {
public:
	explicit MultipanelState(not_null<Main::Session*> session);

	[[nodiscard]] bool enabled() const;
	void setEnabled(bool enabled);
	[[nodiscard]] rpl::producer<bool> enabledValue() const;

	[[nodiscard]] bool chatEnabled(ChatType type) const;
	void setChatEnabled(ChatType type, bool enabled);
	[[nodiscard]] rpl::producer<bool> chatValue(ChatType type) const;

	[[nodiscard]] bool buttonEnabled(ButtonType type) const;
	void setButtonEnabled(ButtonType type, bool enabled);
	[[nodiscard]] rpl::producer<bool> buttonValue(ButtonType type) const;

	[[nodiscard]] rpl::producer<> changes() const;

private:
	const not_null<Main::Session*> _session;
	rpl::variable<bool> _enabled = true;
	std::array<rpl::variable<bool>, kChatTypesCount> _chats;
	std::array<rpl::variable<bool>, kButtonTypesCount> _buttons;
	rpl::event_stream<> _changes;

};

class BarWidget final : public Ui::RpWidget {
public:
	BarWidget(QWidget *parent, Fn<void(QPoint)> contextMenu);

protected:
	void paintEvent(QPaintEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;
	int resizeGetHeight(int newWidth) override;

private:
	Fn<void(QPoint)> _contextMenu;

};

[[nodiscard]] std::string_view ChatPrefKey(ChatType type) {
	switch (type) {
	case ChatType::Private: return "marsgram_multipanel_chat_private";
	case ChatType::Groups: return "marsgram_multipanel_chat_groups";
	case ChatType::Channels: return "marsgram_multipanel_chat_channels";
	case ChatType::Bots: return "marsgram_multipanel_chat_bots";
	case ChatType::Topics: return "marsgram_multipanel_chat_topics";
	case ChatType::kCount: break;
	}
	Unexpected("ChatType in ChatPrefKey.");
}

[[nodiscard]] std::string_view ButtonPrefKey(ButtonType type) {
	switch (type) {
	case ButtonType::Admins: return "marsgram_multipanel_btn_admins";
	case ButtonType::Members: return "marsgram_multipanel_btn_members";
	case ButtonType::RecentActions: return "marsgram_multipanel_btn_recent";
	case ButtonType::Statistics: return "marsgram_multipanel_btn_stats";
	case ButtonType::StopBot: return "marsgram_multipanel_btn_stop_bot";
	case ButtonType::Photos: return "marsgram_multipanel_btn_photos";
	case ButtonType::Videos: return "marsgram_multipanel_btn_videos";
	case ButtonType::Files: return "marsgram_multipanel_btn_files";
	case ButtonType::Music: return "marsgram_multipanel_btn_music";
	case ButtonType::Links: return "marsgram_multipanel_btn_links";
	case ButtonType::Voice: return "marsgram_multipanel_btn_voice";
	case ButtonType::Gifs: return "marsgram_multipanel_btn_gifs";
	case ButtonType::kCount: break;
	}
	Unexpected("ButtonType in ButtonPrefKey.");
}

[[nodiscard]] int ChatIndex(ChatType type) {
	const auto result = int(type);

	Ensures(result >= 0 && result < kChatTypesCount);
	return result;
}

[[nodiscard]] int ButtonIndex(ButtonType type) {
	const auto result = int(type);

	Ensures(result >= 0 && result < kButtonTypesCount);
	return result;
}

[[nodiscard]] MultipanelState &LookupState(not_null<Main::Session*> session) {
	static auto states = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<MultipanelState>>();
	auto i = states.find(session);
	if (i == end(states)) {
		i = states.emplace(
			session,
			std::make_unique<MultipanelState>(session)).first;
		session->lifetime().add([=] {
			states.remove(session);
		});
	}
	return *i->second;
}

[[nodiscard]] ChatType ResolveChatType(
		not_null<PeerData*> peer,
		MsgId topicRootId) {
	if (topicRootId) {
		return ChatType::Topics;
	} else if (const auto user = peer->asUser()) {
		return user->isBot() ? ChatType::Bots : ChatType::Private;
	} else if (peer->isBroadcast() || peer->isMonoforum()) {
		return ChatType::Channels;
	}
	return ChatType::Groups;
}

[[nodiscard]] UserData *StoppableBot(not_null<PeerData*> peer) {
	const auto user = peer->asUser();
	if (!user
		|| !user->isBot()
		|| user->isSupport()
		|| user->isInaccessible()
		|| user->isSelf()
		|| user->isRepliesChat()
		|| user->isVerifyCodes()) {
		return nullptr;
	}
	return user;
}

[[nodiscard]] Storage::SharedMediaType MediaTypeForButton(ButtonType type) {
	using MediaType = Storage::SharedMediaType;
	switch (type) {
	case ButtonType::Photos: return MediaType::Photo;
	case ButtonType::Videos: return MediaType::Video;
	case ButtonType::Files: return MediaType::File;
	case ButtonType::Music: return MediaType::MusicFile;
	case ButtonType::Links: return MediaType::Link;
	case ButtonType::Voice: return MediaType::RoundVoiceFile;
	case ButtonType::Gifs: return MediaType::GIF;
	default: break;
	}
	Unexpected("ButtonType in MediaTypeForButton.");
}

[[nodiscard]] QString HideChatText(ChatType type) {
	switch (type) {
	case ChatType::Private:
		return tr::lng_marsgram_multipanel_hide_private(tr::now);
	case ChatType::Groups:
		return tr::lng_marsgram_multipanel_hide_groups(tr::now);
	case ChatType::Channels:
		return tr::lng_marsgram_multipanel_hide_channels(tr::now);
	case ChatType::Bots:
		return tr::lng_marsgram_multipanel_hide_bots(tr::now);
	case ChatType::Topics:
		return tr::lng_marsgram_multipanel_hide_topics(tr::now);
	case ChatType::kCount: break;
	}
	Unexpected("ChatType in HideChatText.");
}

[[nodiscard]] rpl::producer<QString> ChatTypeTitle(ChatType type) {
	switch (type) {
	case ChatType::Private: return tr::lng_marsgram_multipanel_in_private();
	case ChatType::Groups: return tr::lng_marsgram_multipanel_in_groups();
	case ChatType::Channels:
		return tr::lng_marsgram_multipanel_in_channels();
	case ChatType::Bots: return tr::lng_marsgram_multipanel_in_bots();
	case ChatType::Topics: return tr::lng_marsgram_multipanel_in_topics();
	case ChatType::kCount: break;
	}
	Unexpected("ChatType in ChatTypeTitle.");
}

[[nodiscard]] const style::icon *ChatTypeIcon(ChatType type) {
	switch (type) {
	case ChatType::Private: return &st::menuIconProfile;
	case ChatType::Groups: return &st::menuIconGroups;
	case ChatType::Channels: return &st::menuIconChannel;
	case ChatType::Bots: return &st::menuIconBot;
	case ChatType::Topics: return &st::menuIconTopics;
	case ChatType::kCount: break;
	}
	Unexpected("ChatType in ChatTypeIcon.");
}

[[nodiscard]] rpl::producer<QString> ButtonTitle(ButtonType type) {
	switch (type) {
	case ButtonType::Admins: return tr::lng_manage_peer_administrators();
	case ButtonType::Members: return tr::lng_manage_peer_members();
	case ButtonType::RecentActions:
		return tr::lng_manage_peer_recent_actions();
	case ButtonType::Statistics: return tr::lng_stats_title();
	case ButtonType::StopBot: return tr::lng_profile_block_bot();
	case ButtonType::Photos: return tr::lng_media_type_photos();
	case ButtonType::Videos: return tr::lng_media_type_videos();
	case ButtonType::Files: return tr::lng_media_type_files();
	case ButtonType::Music: return tr::lng_all_music();
	case ButtonType::Links: return tr::lng_all_links();
	case ButtonType::Voice: return tr::lng_all_voice();
	case ButtonType::Gifs: return tr::lng_media_type_gifs();
	case ButtonType::kCount: break;
	}
	Unexpected("ButtonType in ButtonTitle.");
}

[[nodiscard]] const style::icon *ButtonSettingsIcon(ButtonType type) {
	switch (type) {
	case ButtonType::Admins: return &st::menuIconAdmin;
	case ButtonType::Members: return &st::menuIconGroups;
	case ButtonType::RecentActions: return &st::menuIconGroupLog;
	case ButtonType::Statistics: return &st::menuIconStats;
	case ButtonType::StopBot: return &st::historyMultipanelSettingsStopBot;
	case ButtonType::Photos: return &st::menuIconPhoto;
	case ButtonType::Videos: return &st::historyMultipanelSettingsVideo;
	case ButtonType::Files: return &st::menuIconFile;
	case ButtonType::Music: return &st::menuIconSoundOn;
	case ButtonType::Links: return &st::menuIconLink;
	case ButtonType::Voice: return &st::historyMultipanelSettingsVoice;
	case ButtonType::Gifs: return &st::menuIconGif;
	case ButtonType::kCount: break;
	}
	Unexpected("ButtonType in ButtonSettingsIcon.");
}

struct BarIcons {
	not_null<const style::icon*> normal;
	not_null<const style::icon*> over;
};

[[nodiscard]] BarIcons ButtonBarIcons(ButtonType type) {
	switch (type) {
	case ButtonType::Admins:
		return {
			&st::historyMultipanelActionAdmins,
			&st::historyMultipanelActionAdminsOver,
		};
	case ButtonType::Members:
		return {
			&st::historyMultipanelActionMembers,
			&st::historyMultipanelActionMembersOver,
		};
	case ButtonType::RecentActions:
		return {
			&st::historyMultipanelActionRecent,
			&st::historyMultipanelActionRecentOver,
		};
	case ButtonType::Statistics:
		return {
			&st::historyMultipanelActionStats,
			&st::historyMultipanelActionStatsOver,
		};
	case ButtonType::StopBot:
		return {
			&st::historyMultipanelActionStopBot,
			&st::historyMultipanelActionStopBotOver,
		};
	case ButtonType::Photos:
		return {
			&st::historyMultipanelMediaPhoto,
			&st::historyMultipanelMediaPhotoOver,
		};
	case ButtonType::Videos:
		return {
			&st::historyMultipanelMediaVideo,
			&st::historyMultipanelMediaVideoOver,
		};
	case ButtonType::Files:
		return {
			&st::historyMultipanelMediaFile,
			&st::historyMultipanelMediaFileOver,
		};
	case ButtonType::Music:
		return {
			&st::historyMultipanelMediaMusic,
			&st::historyMultipanelMediaMusicOver,
		};
	case ButtonType::Links:
		return {
			&st::historyMultipanelMediaLink,
			&st::historyMultipanelMediaLinkOver,
		};
	case ButtonType::Voice:
		return {
			&st::historyMultipanelMediaVoice,
			&st::historyMultipanelMediaVoiceOver,
		};
	case ButtonType::Gifs:
		return {
			&st::historyMultipanelMediaGif,
			&st::historyMultipanelMediaGifOver,
		};
	case ButtonType::kCount: break;
	}
	Unexpected("ButtonType in ButtonBarIcons.");
}

void AddToggleRow(
		not_null<Ui::VerticalLayout*> container,
		rpl::producer<QString> text,
		not_null<const style::icon*> icon,
		rpl::producer<bool> toggled,
		Fn<void(bool)> onToggle) {
	const auto button = container->add(object_ptr<Ui::SettingsButton>(
		container,
		std::move(text),
		st::settingsButton));
	const auto iconWidget = Ui::CreateChild<Ui::RpWidget>(button);
	iconWidget->setAttribute(Qt::WA_TransparentForMouseEvents);
	iconWidget->resize(icon->size());
	iconWidget->show();
	button->sizeValue(
	) | rpl::on_next([=](QSize size) {
		const auto center = st::settingsButton.iconLeft
			+ st::menuIconAdmin.width() / 2;
		iconWidget->moveToLeft(
			center - iconWidget->width() / 2,
			(size.height() - iconWidget->height()) / 2,
			size.width());
	}, iconWidget->lifetime());
	iconWidget->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(iconWidget);
		icon->paint(p, 0, 0, iconWidget->width());
	}, iconWidget->lifetime());
	button->toggleOn(std::move(toggled));
	button->toggledChanges(
	) | rpl::on_next(std::move(onToggle), button->lifetime());
}

MultipanelState::MultipanelState(not_null<Main::Session*> session)
: _session(session) {
	_enabled = session->local().readPref<bool>(kEnabledPref, true);
	for (auto i = 0; i != kChatTypesCount; ++i) {
		const auto type = ChatType(i);
		_chats[i] = session->local().readPref<bool>(ChatPrefKey(type), true);
	}
	for (auto i = 0; i != kButtonTypesCount; ++i) {
		const auto type = ButtonType(i);
		_buttons[i] = session->local().readPref<bool>(
			ButtonPrefKey(type),
			true);
	}
}

bool MultipanelState::enabled() const {
	return _enabled.current();
}

void MultipanelState::setEnabled(bool enabled) {
	if (_enabled.current() == enabled) {
		return;
	}
	_session->local().writePref<bool>(kEnabledPref, enabled);
	_enabled = enabled;
	_changes.fire({});
	Core::MarsgramSettingsChanged(_session);
}

rpl::producer<bool> MultipanelState::enabledValue() const {
	return _enabled.value();
}

bool MultipanelState::chatEnabled(ChatType type) const {
	return _chats[ChatIndex(type)].current();
}

void MultipanelState::setChatEnabled(ChatType type, bool enabled) {
	auto &value = _chats[ChatIndex(type)];
	if (value.current() == enabled) {
		return;
	}
	_session->local().writePref<bool>(ChatPrefKey(type), enabled);
	value = enabled;
	_changes.fire({});
	Core::MarsgramSettingsChanged(_session);
}

rpl::producer<bool> MultipanelState::chatValue(ChatType type) const {
	return _chats[ChatIndex(type)].value();
}

bool MultipanelState::buttonEnabled(ButtonType type) const {
	return _buttons[ButtonIndex(type)].current();
}

void MultipanelState::setButtonEnabled(ButtonType type, bool enabled) {
	auto &value = _buttons[ButtonIndex(type)];
	if (value.current() == enabled) {
		return;
	}
	_session->local().writePref<bool>(ButtonPrefKey(type), enabled);
	value = enabled;
	_changes.fire({});
	Core::MarsgramSettingsChanged(_session);
}

rpl::producer<bool> MultipanelState::buttonValue(ButtonType type) const {
	return _buttons[ButtonIndex(type)].value();
}

rpl::producer<> MultipanelState::changes() const {
	return _changes.events();
}

BarWidget::BarWidget(QWidget *parent, Fn<void(QPoint)> contextMenu)
: Ui::RpWidget(parent)
, _contextMenu(std::move(contextMenu)) {
	setAttribute(Qt::WA_OpaquePaintEvent);
	resize(0, st::historyMultipanelBarHeight);
}

void BarWidget::paintEvent(QPaintEvent *e) {
	QPainter(this).fillRect(e->rect(), st::topBarBg);
}

void BarWidget::contextMenuEvent(QContextMenuEvent *e) {
	e->accept();
	if (_contextMenu) {
		_contextMenu(e->globalPos());
	}
}

int BarWidget::resizeGetHeight(int newWidth) {
	return st::historyMultipanelBarHeight;
}

[[nodiscard]] QString PanelKey(std::string_view key) {
	return QString::fromLatin1(key.data(), key.size());
}

} // namespace

QJsonObject MultipanelSettings(not_null<Main::Session*> session) {
	const auto &state = LookupState(session);
	auto result = QJsonObject{ { u"enabled"_q, state.enabled() } };
	for (auto i = 0; i != kChatTypesCount; ++i) {
		const auto type = ChatType(i);
		result.insert(PanelKey(ChatPrefKey(type)), state.chatEnabled(type));
	}
	for (auto i = 0; i != kButtonTypesCount; ++i) {
		const auto type = ButtonType(i);
		result.insert(PanelKey(ButtonPrefKey(type)), state.buttonEnabled(type));
	}
	return result;
}

bool ValidMultipanelSettings(const QJsonObject &settings) {
	for (auto i = 0; i != kChatTypesCount; ++i) {
		if (!settings.value(PanelKey(ChatPrefKey(ChatType(i)))).isBool()) {
			return false;
		}
	}
	for (auto i = 0; i != kButtonTypesCount; ++i) {
		if (!settings.value(PanelKey(ButtonPrefKey(ButtonType(i)))).isBool()) {
			return false;
		}
	}
	return settings.value(u"enabled"_q).isBool();
}

void ApplyMultipanelSettings(
		not_null<Main::Session*> session,
		const QJsonObject &settings) {
	auto &state = LookupState(session);
	state.setEnabled(settings.value(u"enabled"_q).toBool());
	for (auto i = 0; i != kChatTypesCount; ++i) {
		const auto type = ChatType(i);
		const auto key = PanelKey(ChatPrefKey(type));
		state.setChatEnabled(type, settings.value(key).toBool());
	}
	for (auto i = 0; i != kButtonTypesCount; ++i) {
		const auto type = ButtonType(i);
		const auto key = PanelKey(ButtonPrefKey(type));
		state.setButtonEnabled(type, settings.value(key).toBool());
	}
}

void MultipanelSettingsBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	auto &state = LookupState(session);

	box->setTitle(tr::lng_marsgram_multipanel_title());
	box->setWidth(st::boxWideWidth);
	box->setStyle(st::historyMultipanelBox);
	box->addTopButton(st::boxTitleClose, [=] { box->closeBox(); });

	const auto container = box->verticalLayout();

	const auto enabled = container->add(object_ptr<Ui::SettingsButton>(
		container,
		tr::lng_marsgram_multipanel_enable(),
		st::settingsButtonNoIcon));
	enabled->toggleOn(state.enabledValue());
	enabled->toggledChanges(
	) | rpl::on_next([=](bool toggled) {
		LookupState(session).setEnabled(toggled);
	}, enabled->lifetime());

	Ui::AddSkip(container);
	Ui::AddDivider(container);
	Ui::AddSkip(container);
	Ui::AddSubsectionTitle(
		container,
		tr::lng_marsgram_multipanel_chat_types());

	for (auto i = 0; i != kChatTypesCount; ++i) {
		const auto type = ChatType(i);
		AddToggleRow(
			container,
			ChatTypeTitle(type),
			ChatTypeIcon(type),
			state.chatValue(type),
			[=](bool toggled) {
				LookupState(session).setChatEnabled(type, toggled);
			});
	}

	Ui::AddSkip(container);
	Ui::AddDivider(container);
	Ui::AddSkip(container);
	Ui::AddSubsectionTitle(
		container,
		tr::lng_marsgram_multipanel_buttons());

	for (auto i = 0; i != kButtonTypesCount; ++i) {
		const auto type = ButtonType(i);
		AddToggleRow(
			container,
			ButtonTitle(type),
			ButtonSettingsIcon(type),
			state.buttonValue(type),
			[=](bool toggled) {
				LookupState(session).setButtonEnabled(type, toggled);
			});
	}
	Ui::AddDividerText(container, tr::lng_marsgram_panel_order_about());
	Ui::AddSkip(container);
	Ui::AddSubsectionTitle(container, tr::lng_marsgram_panel_order());
	for (auto i = 0; i != kChatTypesCount; ++i) {
		const auto type = ChatType(i);
		const auto edit = container->add(object_ptr<Ui::SettingsButton>(
			container,
			ChatTypeTitle(type),
			st::settingsButtonNoIcon));
		edit->setClickedCallback([=] {
			controller->show(Box(
				Settings::MarsgramLayoutBox,
				session,
				PanelLayout(type),
				edit->accessibilityName()), Ui::LayerOption::KeepOther);
		});
	}
}

MultipanelBar::MultipanelBar(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	not_null<History*> history,
	Data::ForumTopic *topic,
	Data::SavedSublist *sublist)
: _controller(controller)
, _history(history)
, _peer(history->peer)
, _topicRootId(topic ? topic->rootId() : MsgId(0))
, _sublist(sublist)
, _monoforumPeerId(sublist ? sublist->sublistPeer()->id : PeerId(0))
, _migrated(resolveMigrated())
, _wrap(
	parent,
	object_ptr<BarWidget>(
		parent,
		[=](QPoint globalPos) { showContextMenu(globalPos); }))
, _shadow(std::make_unique<Ui::PlainShadow>(parent))
, _chatType(uchar(ResolveChatType(_peer, _topicRootId))) {
	_wrap.hide(anim::type::instant);
	_shadow->hide();

	_shadow->showOn(rpl::combine(
		_wrap.shownValue(),
		_wrap.heightValue(),
		rpl::mappers::_1 && rpl::mappers::_2 > 0
	) | rpl::filter([=](bool shown) {
		return (shown == _shadow->isHidden());
	}));

	setup();
}

MultipanelBar::~MultipanelBar() = default;

PeerData *MultipanelBar::resolveMigrated() const {
	if (_topicRootId || !_sublist.null()) {
		return nullptr;
	}
	const auto migrated = _history->migrateFrom();
	return migrated ? migrated->peer.get() : nullptr;
}

void MultipanelBar::setShadowGeometryPostprocess(
		Fn<QRect(QRect)> postprocess) {
	_shadowGeometryPostprocess = std::move(postprocess);
	updateShadowGeometry(_wrap.geometry());
}

void MultipanelBar::updateShadowGeometry(QRect wrapGeometry) {
	const auto regular = QRect(
		wrapGeometry.x(),
		wrapGeometry.y() + wrapGeometry.height(),
		wrapGeometry.width(),
		st::lineWidth);
	_shadow->setGeometry(_shadowGeometryPostprocess
		? _shadowGeometryPostprocess(regular)
		: regular);
}

void MultipanelBar::setup() {
	_wrap.geometryValue(
	) | rpl::on_next([=](QRect rect) {
		updateShadowGeometry(rect);
	}, _wrap.lifetime());

	const auto bar = _wrap.entity();
	for (auto i = 0; i != kButtonsCount; ++i) {
		const auto type = ButtonType(i);
		const auto button = Ui::CreateChild<Ui::IconButton>(
			bar,
			st::historyMultipanelButton);
		const auto icons = ButtonBarIcons(type);
		button->setIconOverride(icons.normal, icons.over);
		button->hide();
		button->setClickedCallback([=] {
			openButton(i);
		});
		_buttons[i] = button;
	}

	bar->widthValue(
	) | rpl::on_next([=](int width) {
		layoutButtons(width);
	}, bar->lifetime());

	using Flag = Data::PeerUpdate::Flag;
	_peer->session().changes().peerFlagsValue(
		_peer,
		Flag::Rights
			| Flag::FullInfo
			| Flag::Admins
			| Flag::ChannelAmIn
			| Flag::Migration
			| Flag::IsBlocked
			| Flag::IsBot
	) | rpl::on_next([=] {
		if (!_inited) {
			return;
		}
		const auto chatType = uchar(ResolveChatType(_peer, _topicRootId));
		const auto migrated = resolveMigrated();
		if (migrated != _migrated) {
			_migrated = migrated;
			for (auto i = 0; i != kMediaButtonsCount; ++i) {
				_mediaSubscribed[i] = false;
				_mediaLifetimes[i].destroy();
				_mediaCounts[i] = 0;
			}
			_chatType = chatType;
			refreshSubscriptions();
		} else if (chatType != _chatType) {
			_chatType = chatType;
			refreshSubscriptions();
		}
		refreshButtons(anim::type::normal);
	}, lifetime());

	rpl::merge(
		LookupState(&_history->session()).changes(),
		Data::MarsgramLayoutChanges(&_history->session())
	) | rpl::on_next([=] {
		refreshSubscriptions();
		refreshButtons(anim::type::normal);
	}, lifetime());

	refreshSubscriptions();
	_inited = true;
	refreshButtons(anim::type::instant);
}

void MultipanelBar::refreshSubscriptions() {
	const auto &state = LookupState(&_history->session());
	const auto layout = PanelLayout(ChatType(_chatType));
	const auto order = Data::MarsgramOrderFor(&_history->session(), layout);
	const auto keys = Data::DefaultMarsgramOrder(layout).keys;
	const auto chatAllowed = state.enabled()
		&& state.chatEnabled(ChatType(_chatType));
	_refreshingSubscriptions = true;
	const auto guard = gsl::finally([&] {
		_refreshingSubscriptions = false;
	});

	for (auto i = 0; i != kMediaButtonsCount; ++i) {
		const auto type = ButtonType(kFirstMediaButton + i);
		const auto want = chatAllowed && state.buttonEnabled(type)
			&& order.shown(keys.at(int(type)));
		if (want && !_mediaSubscribed[i]) {
			_mediaSubscribed[i] = true;
			Info::Profile::SharedMediaCountValue(
				_peer,
				_topicRootId,
				_monoforumPeerId,
				_migrated,
				MediaTypeForButton(type)
			) | rpl::distinct_until_changed(
			) | rpl::on_next([=](int count) {
				_mediaCounts[i] = count;
				if (_inited && !_refreshingSubscriptions) {
					refreshButtons(anim::type::normal);
				}
			}, _mediaLifetimes[i]);
		} else if (!want && _mediaSubscribed[i]) {
			_mediaSubscribed[i] = false;
			_mediaLifetimes[i].destroy();
			_mediaCounts[i] = 0;
		}
	}
}

void MultipanelBar::refreshButtons(anim::type animated) {
	const auto &state = LookupState(&_history->session());
	const auto chatAllowed = state.enabled()
		&& state.chatEnabled(ChatType(_chatType));

	const auto chat = _peer->asChat();
	const auto channel = _peer->asChannel();
	const auto realChannel = (channel
		&& !channel->isMonoforum()
		&& !channel->isCommunity())
		? channel
		: nullptr;
	const auto isChatAdmin = chat
		&& chat->amIn()
		&& (chat->amCreator() || chat->hasAdminRights());
	const auto isChannelAdmin = realChannel
		&& (realChannel->amCreator() || realChannel->hasAdminRights());

	const auto stoppableBot = StoppableBot(_peer);
	if (stoppableBot) {
		const auto blocked = stoppableBot->isBlocked();
		const auto &normal = blocked
			? st::historyMultipanelActionRestartBot
			: st::historyMultipanelActionStopBot;
		const auto &over = blocked
			? st::historyMultipanelActionRestartBotOver
			: st::historyMultipanelActionStopBotOver;
		const auto button = _buttons[int(ButtonType::StopBot)];
		button->setIconOverride(&normal, &over);
		button->setAccessibleName(blocked
			? tr::lng_profile_restart_bot(tr::now)
			: tr::lng_profile_block_bot(tr::now));
	}

	const auto allowedByPeer = [&](ButtonType type) -> bool {
		switch (type) {
		case ButtonType::Admins:
			return isChatAdmin || isChannelAdmin;
		case ButtonType::Members:
			if (chat) {
				return chat->amIn();
			} else if (realChannel) {
				return realChannel->isMegagroup()
					? realChannel->canViewMembers()
					: (isChannelAdmin && realChannel->canViewMembers());
			}
			return false;
		case ButtonType::RecentActions:
			return isChannelAdmin;
		case ButtonType::Statistics:
			return realChannel
				&& (realChannel->flags() & ChannelDataFlag::CanGetStatistics);
		case ButtonType::StopBot:
			return (stoppableBot != nullptr);
		default:
			return _mediaCounts[int(type) - kFirstMediaButton] > 0;
		}
	};

	auto visible = std::array<bool, kButtonsCount>{};
	const auto layout = PanelLayout(ChatType(_chatType));
	const auto order = Data::MarsgramOrderFor(&_history->session(), layout);
	const auto keys = Data::DefaultMarsgramOrder(layout).keys;
	auto anyVisible = false;
	for (auto i = 0; i != kButtonsCount; ++i) {
		const auto type = ButtonType(i);
		visible[i] = chatAllowed
			&& state.buttonEnabled(type)
			&& order.shown(keys.at(i))
			&& allowedByPeer(type);
		if (visible[i]) {
			anyVisible = true;
		}
	}

	if (anyVisible || _wrap.isHidden()) {
		for (auto i = 0; i != kButtonsCount; ++i) {
			_buttons[i]->setVisible(visible[i]);
		}
		layoutButtons(_wrap.entity()->width());
	}
	_shouldBeShown = anyVisible;
	_wrap.toggle(_shouldBeShown, animated);
}

void MultipanelBar::openButton(int index) {
	const auto type = ButtonType(index);
	if (index < kFirstMediaButton) {
		if (type == ButtonType::Admins) {
			ParticipantsBoxController::Start(
				_controller,
				_peer,
				ParticipantsBoxController::Role::Admins);
		} else if (type == ButtonType::Members) {
			ParticipantsBoxController::Start(
				_controller,
				_peer,
				ParticipantsBoxController::Role::Members);
		} else if (type == ButtonType::StopBot) {
			if (const auto bot = StoppableBot(_peer)) {
				const auto show = _controller->uiShow();
				if (show->showFrozenError()) {
					return;
				} else if (bot->isBlocked()) {
					Window::PeerMenuUnblockUserWithBotRestart(show, bot);
				} else {
					bot->session().api().blockedPeers().block(bot);
				}
			}
		} else if (const auto channel = _peer->asChannel()) {
			if (channel->isMonoforum() || channel->isCommunity()) {
				return;
			} else if (type == ButtonType::RecentActions) {
				_controller->showSection(
					std::make_shared<AdminLog::SectionMemento>(channel));
			} else if (type == ButtonType::Statistics) {
				_controller->showSection(
					Info::Statistics::Make(channel, {}, {}));
			}
		}
		return;
	}
	const auto mediaType = MediaTypeForButton(type);
	const auto topic = _topicRootId
		? _peer->forumTopicFor(_topicRootId)
		: nullptr;
	if (_topicRootId && !topic) {
		return;
	}
	if (!_sublist.null() && !_sublist.get()) {
		return;
	}
	const auto sublist = _sublist.get();
	const auto separateId = Info::Media::SeparateId(
		_peer,
		_topicRootId,
		sublist,
		mediaType);
	if (separateId && Core::App().separateWindowFor(separateId)) {
		_controller->showInNewWindow(separateId);
	} else {
		_controller->showSection(_topicRootId
			? std::make_shared<Info::Memento>(
				topic,
				Info::Section(mediaType))
			: sublist
			? std::make_shared<Info::Memento>(
				sublist,
				Info::Section(mediaType))
			: std::make_shared<Info::Memento>(
				_peer,
				Info::Section(mediaType)));
	}
}

void MultipanelBar::layoutButtons(int width) {
	auto visible = std::vector<Ui::IconButton*>();
	visible.reserve(kButtonsCount);
	const auto layout = PanelLayout(ChatType(_chatType));
	const auto order = Data::MarsgramOrderFor(&_history->session(), layout);
	const auto keys = Data::DefaultMarsgramOrder(layout).keys;
	for (const auto &key : order.keys) {
		const auto button = _buttons[keys.indexOf(key)];
		if (button && !button->isHidden()) {
			visible.push_back(button);
		}
	}
	if (visible.empty()) {
		return;
	}
	const auto padding = st::historyMultipanelBarPadding;
	const auto buttonWidth = st::historyMultipanelButton.width;
	const auto count = int(visible.size());
	const auto available = std::max(
		width - padding.left() - padding.right(),
		0);
	const auto step = (count > 1 && count * buttonWidth > available)
		? std::max(
			st::historyMultipanelButtonMinStep,
			(available - buttonWidth) / (count - 1))
		: buttonWidth;
	auto left = padding.left();
	for (const auto button : visible) {
		button->moveToLeft(left, 0, width);
		left += step;
	}
}

void MultipanelBar::showContextMenu(QPoint globalPos) {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		&_wrap,
		st::popupMenuWithIcons);
	const auto chatType = ChatType(_chatType);
	const auto weak = base::make_weak(_controller);

	_menu->addAction(
		HideChatText(chatType),
		[=] {
			if (const auto strong = weak.get()) {
				LookupState(&strong->session()).setChatEnabled(
					chatType,
					false);
			}
		},
		&st::menuIconStealth);
	_menu->addAction(
		tr::lng_menu_settings(tr::now),
		[=] {
			if (const auto strong = weak.get()) {
				strong->show(Box(MultipanelSettingsBox, strong));
			}
		},
		&st::menuIconSettings);
	_menu->addAction(
		tr::lng_marsgram_multipanel_disable(tr::now),
		[=] {
			if (const auto strong = weak.get()) {
				LookupState(&strong->session()).setEnabled(false);
			}
		},
		&st::menuIconCancel);
	_menu->popup(globalPos);
}

void MultipanelBar::raise() {
	_wrap.raise();
	_shadow->raise();
}

void MultipanelBar::finishAnimating() {
	_wrap.finishAnimating();
}

void MultipanelBar::move(int x, int y) {
	_wrap.move(x, y);
}

void MultipanelBar::resizeToWidth(int width) {
	_wrap.entity()->resizeToWidth(width);
}

int MultipanelBar::height() const {
	return _wrap.height();
}

rpl::producer<int> MultipanelBar::heightValue() const {
	return _wrap.heightValue();
}

} // namespace HistoryView
