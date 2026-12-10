/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "chat_helpers/send_confirm_preview.h"

#include "api/api_toggling_media.h"
#include "base/call_delayed.h"
#include "base/event_filter.h"
#include "chat_helpers/compose/compose_show.h"
#include "core/shortcuts.h"
#include "data/stickers/data_stickers.h"
#include "data/data_document.h"
#include "data/data_marsgram.h"
#include "data/data_photo.h"
#include "data/data_session.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/dropdown_menu.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/wrap/fade_wrap.h"
#include "ui/rect.h"
#include "window/window_media_preview.h"
#include "window/window_session_controller.h"

#include "styles/style_chat.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtCore/QCoreApplication>
#include <QtGui/QtEvents>

namespace ChatHelpers {
namespace {

struct ConfirmPreviewState {
	base::unique_qptr<Window::MediaPreviewWidget> mediaPreview;
	base::unique_qptr<Ui::AbstractButton> clickable;
	base::unique_qptr<Ui::FadeWrap<Ui::DropdownMenu>> menuWrap;
	Fn<void()> quickSend;
	Fn<void()> onClosed;
	rpl::lifetime keyFilterLifetime;
	rpl::lifetime shutdownGuard;
	bool shortcutsPaused = false;
	bool hiding = false;

	void unpauseShortcuts() {
		if (std::exchange(shortcutsPaused, false)) {
			Shortcuts::Unpause();
		}
	}

	void clear() {
		unpauseShortcuts();
		keyFilterLifetime.destroy();
		shutdownGuard.destroy();
		menuWrap.reset();
		mediaPreview.reset();
		clickable.reset();
	}

	~ConfirmPreviewState() {
		unpauseShortcuts();
	}
};

using ActiveEntry = std::pair<std::weak_ptr<ConfirmPreviewState>, Fn<void()>>;

[[nodiscard]] base::flat_map<not_null<QWidget*>, ActiveEntry> &ActiveMap() {
	static auto result = base::flat_map<not_null<QWidget*>, ActiveEntry>();
	return result;
}

void RemoveActiveEntry(
		not_null<QWidget*> key,
		const std::shared_ptr<ConfirmPreviewState> &state) {
	auto &active = ActiveMap();
	const auto i = active.find(key);
	if (i != end(active) && i->second.first.lock() == state) {
		active.erase(i);
	}
}

} // namespace

bool ShowSendConfirmPreview(SendConfirmPreviewArgs &&args) {
	if (!args.show) {
		return false;
	}
	const auto controller = args.show->resolveWindow();
	if (!controller) {
		return false;
	}
	const auto validDocument = args.document
		&& (args.document->isAnimation() || args.document->sticker())
		&& !args.document->isVideoMessage();
	if (!validDocument && !args.photo) {
		return false;
	}

	const auto mainwidget = controller->widget()->bodyWidget();
	const auto previous = ActiveMap().find(mainwidget);
	if (previous != end(ActiveMap())) {
		const auto closePrevious = std::move(previous->second.second);
		ActiveMap().erase(previous);
		if (closePrevious) {
			closePrevious();
		}
	}

	const auto state = std::make_shared<ConfirmPreviewState>();
	state->quickSend = std::move(args.quickSend);
	state->onClosed = std::move(args.onClosed);

	state->mediaPreview = base::make_unique_q<Window::MediaPreviewWidget>(
		mainwidget,
		controller);
	state->mediaPreview->setCustomDuration(st::defaultToggle.duration);
	state->mediaPreview->setHideEmoji(true);
	state->clickable = base::make_unique_q<Ui::AbstractButton>(mainwidget);

	const auto hideAll = [=] {
		if (state->hiding) {
			return;
		}
		state->hiding = true;
		state->unpauseShortcuts();
		state->quickSend = nullptr;
		RemoveActiveEntry(mainwidget, state);
		if (const auto onClosed = base::take(state->onClosed)) {
			onClosed();
		}
		if (state->clickable) {
			state->clickable->setAttribute(Qt::WA_TransparentForMouseEvents);
		}
		if (state->mediaPreview) {
			state->mediaPreview->hidePreview();
		}
		if (state->menuWrap) {
			state->menuWrap->hide(anim::type::normal);
		}
		base::call_delayed(
			st::defaultToggle.duration,
			[state] { state->clear(); });
	};

	ActiveMap().emplace(mainwidget, ActiveEntry{
		state,
		[state] {
			state->hiding = true;
			state->quickSend = nullptr;
			if (const auto onClosed = base::take(state->onClosed)) {
				onClosed();
			}
			state->clear();
		},
	});

	state->clickable->setClickedCallback(hideAll);
	Shortcuts::Pause();
	state->shortcutsPaused = true;
	const auto clickableRaw = state->clickable.get();
	base::install_event_filter(QCoreApplication::instance(), [=](
			not_null<QEvent*> e) {
		if (state->hiding) {
			return base::EventFilterResult::Continue;
		}
		const auto type = e->type();
		if ((type != QEvent::KeyPress && type != QEvent::KeyRelease)
			|| !clickableRaw->window()->isActiveWindow()) {
			return base::EventFilterResult::Continue;
		}
		const auto k = static_cast<QKeyEvent*>(e.get());
		if (type == QEvent::KeyPress) {
			if (k->key() == Qt::Key_Escape) {
				hideAll();
			} else if ((k->key() == Qt::Key_Return
					|| k->key() == Qt::Key_Enter)
				&& (k->modifiers() & Qt::ControlModifier)) {
				const auto send = base::take(state->quickSend);
				hideAll();
				if (send) {
					send();
				}
			}
		}
		return base::EventFilterResult::Cancel;
	}, state->keyFilterLifetime);

	auto menu = object_ptr<Ui::DropdownMenu>(
		mainwidget,
		st::dropdownMenuWithIcons);
	menu->setAutoHiding(false);
	menu->setHiddenCallback(crl::guard(clickableRaw, hideAll));
	auto wrappedCallback = Ui::Menu::MenuCallback(
		[base = Ui::Menu::CreateAddActionCallback(menu.data()), hideAll](
				Ui::Menu::MenuCallback::Args a) {
			if (a.handler) {
				a.handler = [handler = std::move(a.handler), hideAll] {
					hideAll();
					handler();
				};
			}
			return base(std::move(a));
		});
	if (args.fillMenu) {
		args.fillMenu(wrappedCallback);
	}
	if (!menu->empty()) {
		wrappedCallback({ .isSeparator = true });
	}
	const auto show = args.show;
	const auto feature = args.feature;
	wrappedCallback(
		tr::lng_marsgram_disable_send_preview(tr::now),
		[=] {
			if (show->valid()) {
				Data::SetMarsgramFeatureEnabled(
					&show->session(),
					feature,
					false);
			}
		},
		&st::menuIconCancel);

	state->menuWrap = base::make_unique_q<Ui::FadeWrap<Ui::DropdownMenu>>(
		mainwidget,
		std::move(menu));
	state->menuWrap->setDuration(st::defaultToggle.duration);
	state->menuWrap->hide(anim::type::instant);

	if (validDocument) {
		state->mediaPreview->showPreview(args.origin, args.document);
	} else {
		state->mediaPreview->showPreview(args.origin, args.photo);
	}
	state->clickable->show();

	const auto isSticker = validDocument && (args.document->sticker() != nullptr);
	const auto mediaPreviewRaw = state->mediaPreview.get();
	const auto wrapRaw = state->menuWrap.get();
	const auto size = mainwidget->size();

	const auto menuRaw = wrapRaw->entity();
	menuRaw->showFast();
	const auto gap = st::defaultMenu.itemPadding.top();
	const auto margin = st::sendConfirmPreviewMargin;
	const auto minSize = st::sendConfirmPreviewMinSize;
	const auto menuW = menuRaw->width();
	const auto menuH = menuRaw->height();

	const auto availH = std::max(
		size.height() - 2 * margin - gap - menuH,
		minSize);
	const auto availW = std::max(size.width() - 2 * margin, minSize);
	const auto limit = std::min(availH, availW);
	const auto maxContent = isSticker
		? std::min(st::maxStickerSize, limit)
		: std::min(st::maxStickerSize, std::max(limit / 2, minSize / 2));

	mediaPreviewRaw->setMaxContentSize(maxContent);
	mediaPreviewRaw->setGeometry(Rect(size));
	mediaPreviewRaw->setContentShift(-(gap + menuH) / 2);
	clickableRaw->setGeometry(Rect(size));

	const auto menuX = std::clamp(
		(size.width() - menuW) / 2,
		margin,
		std::max(margin, size.width() - margin - menuW));
	const auto menuY = std::clamp(
		mediaPreviewRaw->contentBottom() + gap,
		margin,
		std::max(margin, size.height() - margin - menuH));
	wrapRaw->move(menuX, menuY);
	wrapRaw->show(anim::type::normal);

	mediaPreviewRaw->raise();
	clickableRaw->raise();
	wrapRaw->raise();

	mainwidget->sizeValue(
	) | rpl::skip(1) | rpl::on_next([=](QSize) {
		hideAll();
	}, clickableRaw->lifetime());

	mainwidget->death() | rpl::on_next([state, mainwidget] {
		const auto hold = state;
		state->hiding = true;
		state->quickSend = nullptr;
		state->onClosed = nullptr;
		RemoveActiveEntry(mainwidget, state);
		state->clear();
	}, state->shutdownGuard);

	return true;
}

void FillStickerConfirmExtraActions(
		const Ui::Menu::MenuCallback &addAction,
		std::shared_ptr<Show> show,
		not_null<DocumentData*> document,
		Fn<void()> openSet,
		uint64 recentSetId,
		const style::ComposeIcons *iconsOverride) {
	const auto &icons = iconsOverride
		? *iconsOverride
		: st::defaultComposeIcons;
	const auto toggleFavedSticker = [=] {
		Api::ToggleFavedSticker(
			show,
			document,
			Data::FileOriginStickerSet(Data::Stickers::FavedSetId, 0));
	};
	const auto isFaved = document->owner().stickers().isFaved(document);
	addAction(
		(isFaved
			? tr::lng_faved_stickers_remove
			: tr::lng_faved_stickers_add)(tr::now),
		toggleFavedSticker,
		isFaved ? &icons.menuUnfave : &icons.menuFave);

	if (openSet) {
		addAction(
			tr::lng_context_pack_info(tr::now),
			std::move(openSet),
			&icons.menuStickerSet);
	}

	if (recentSetId == Data::Stickers::RecentSetId) {
		addAction(tr::lng_recent_stickers_remove(tr::now), [=] {
			Api::ToggleRecentSticker(
				document,
				Data::FileOriginStickerSet(recentSetId, 0),
				false);
		}, &icons.menuRecentRemove);
	}
}

} // namespace ChatHelpers
