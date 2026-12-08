/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "history/view/history_view_foreign_chat.h"

#include "chat_helpers/bot_command.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_foreign_chats.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/view/history_view_chat_section.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "ui/boxes/confirm_box.h"
#include "window/section_widget.h"
#include "window/window_controller.h"
#include "window/window_separate_id.h"
#include "window/window_session_controller.h"
#include "styles/style_window.h"

namespace HistoryView {
namespace {

class ForeignSectionWidget final
	: public Window::SectionWidget
	, private Window::EmbeddedSessionHost {
public:
	ForeignSectionWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Main::Session *source,
		not_null<Window::SectionMemento*> inner,
		Window::Column column,
		const QRect &geometry);
	~ForeignSectionWidget();

	Dialogs::RowDescriptor activeChat() const override;
	bool hasTopBarShadow() const override;
	bool forceAnimateBack() const override;
	bool showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) override;
	bool showBackInternal() override;
	bool sameTypeAs(not_null<Window::SectionMemento*> memento) override;
	std::shared_ptr<Window::SectionMemento> createMemento() override;
	rpl::producer<> removeRequests() const override;

	bool searchInChatEmbedded(
		QString query,
		Dialogs::Key chat,
		PeerData *searchFrom = nullptr) override;
	bool showChooseReportMessages(
		not_null<PeerData*> peer,
		Data::ReportInput &&reportInput,
		Fn<void(std::vector<MsgId>)> &&done) override;
	bool clearChooseReportMessages() override;
	bool toggleChooseChatTheme(
		not_null<PeerData*> peer,
		std::optional<bool> show = std::nullopt) override;
	Ui::ChatTheme *customChatTheme() const override;
	bool preventsClose(Fn<void()> &&continueCallback) const override;
	Window::SectionActionResult sendBotCommand(
		Bot::SendCommandRequest request) override;
	Window::SectionActionResult hideSingleUseKeyboard(
		FullMsgId replyToId) override;
	void checkActivation() override;
	bool contentOverlapped(const QRect &globalRect) override;

	QRect floatPlayerAvailableRect() override;
	bool floatPlayerHandleWheelEvent(QEvent *e) override;

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

	void doSetInnerFocus() override;

private:
	bool embeddedShowInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) override;
	void embeddedShowSection(
		std::shared_ptr<Window::SectionMemento> memento,
		const Window::SectionShow &params) override;
	void embeddedShowBack(const Window::SectionShow &params) override;
	void embeddedClearStack(const Window::SectionShow &params) override;

	[[nodiscard]] bool fromSource(not_null<PeerData*> peer) const;
	void scheduleBack(const Window::SectionShow &params);
	void destroyForeign();

	Main::Session *_source = nullptr;
	std::unique_ptr<Window::SessionController> _foreign;
	object_ptr<Window::SectionWidget> _inner = { nullptr };

};

ForeignSectionWidget::ForeignSectionWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	Main::Session *source,
	not_null<Window::SectionMemento*> inner,
	Window::Column column,
	const QRect &geometry)
: SectionWidget(parent, controller)
, _source(source) {
	setGeometry(geometry);
	controller->setActiveChatEntry(Dialogs::RowDescriptor());
	if (!_source) {
		scheduleBack(Window::SectionShow(anim::type::instant));
		return;
	}
	_foreign = std::make_unique<Window::SessionController>(
		_source,
		&controller->window(),
		static_cast<Window::EmbeddedSessionHost*>(this));
	_inner = inner->createWidget(
		this,
		_foreign.get(),
		column,
		QRect(QPoint(), geometry.size()));
	if (!_inner) {
		destroyForeign();
		scheduleBack(Window::SectionShow(anim::type::instant));
		return;
	}
	_inner->showFast();
	_foreign->setActiveChatEntry(_inner->activeChat());

	_source->account().sessionChanges(
	) | rpl::on_next([=] {
		destroyForeign();
		scheduleBack(Window::SectionShow(anim::type::instant));
	}, lifetime());
}

ForeignSectionWidget::~ForeignSectionWidget() {
	destroyForeign();
}

void ForeignSectionWidget::destroyForeign() {
	if (!_foreign) {
		return;
	}
	if (controller()->isLayerShown()) {
		controller()->window().hideSettingsAndLayer(anim::type::instant);
	}
	_inner.destroy();
	_foreign = nullptr;
	_source = nullptr;
}

void ForeignSectionWidget::scheduleBack(const Window::SectionShow &params) {
	crl::on_main(this, [=] {
		controller()->showBackFromStack(params);
	});
}

bool ForeignSectionWidget::fromSource(not_null<PeerData*> peer) const {
	return _source && (&peer->session() == _source);
}

Dialogs::RowDescriptor ForeignSectionWidget::activeChat() const {
	const auto history = _inner
		? _inner->activeChat().key.history()
		: nullptr;
	const auto chat = history
		? Data::LookupForeignChat(&session(), history)
		: nullptr;
	return chat
		? Dialogs::RowDescriptor(
			Dialogs::Key(static_cast<Dialogs::Entry*>(chat)),
			FullMsgId())
		: Dialogs::RowDescriptor();
}

bool ForeignSectionWidget::hasTopBarShadow() const {
	return _inner && _inner->hasTopBarShadow();
}

bool ForeignSectionWidget::forceAnimateBack() const {
	return _inner && _inner->forceAnimateBack();
}

bool ForeignSectionWidget::showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) {
	const auto foreign = dynamic_cast<ForeignSectionMemento*>(memento.get());
	return foreign
		&& _inner
		&& (foreign->source() == _source)
		&& _inner->showInternal(foreign->inner(), params);
}

bool ForeignSectionWidget::showBackInternal() {
	return _inner && _inner->showBackInternal();
}

bool ForeignSectionWidget::sameTypeAs(
		not_null<Window::SectionMemento*> memento) {
	const auto foreign = dynamic_cast<ForeignSectionMemento*>(memento.get());
	return foreign && _inner && _inner->sameTypeAs(foreign->inner());
}

auto ForeignSectionWidget::createMemento()
-> std::shared_ptr<Window::SectionMemento> {
	auto inner = _inner ? _inner->createMemento() : nullptr;
	if (!inner) {
		return nullptr;
	}
	return std::make_shared<ForeignSectionMemento>(
		_source,
		std::move(inner));
}

rpl::producer<> ForeignSectionWidget::removeRequests() const {
	return _inner ? _inner->removeRequests() : rpl::never<>();
}

bool ForeignSectionWidget::searchInChatEmbedded(
		QString query,
		Dialogs::Key chat,
		PeerData *searchFrom) {
	return _inner
		&& chat
		&& (&chat.entry()->session() == _source)
		&& _inner->searchInChatEmbedded(std::move(query), chat, searchFrom);
}

bool ForeignSectionWidget::showChooseReportMessages(
		not_null<PeerData*> peer,
		Data::ReportInput &&reportInput,
		Fn<void(std::vector<MsgId>)> &&done) {
	return _inner
		&& fromSource(peer)
		&& _inner->showChooseReportMessages(
			peer,
			std::move(reportInput),
			std::move(done));
}

bool ForeignSectionWidget::clearChooseReportMessages() {
	return _inner && _inner->clearChooseReportMessages();
}

bool ForeignSectionWidget::toggleChooseChatTheme(
		not_null<PeerData*> peer,
		std::optional<bool> show) {
	return _inner
		&& fromSource(peer)
		&& _inner->toggleChooseChatTheme(peer, show);
}

Ui::ChatTheme *ForeignSectionWidget::customChatTheme() const {
	return _inner ? _inner->customChatTheme() : nullptr;
}

bool ForeignSectionWidget::preventsClose(
		Fn<void()> &&continueCallback) const {
	return _inner && _inner->preventsClose(std::move(continueCallback));
}

Window::SectionActionResult ForeignSectionWidget::sendBotCommand(
		Bot::SendCommandRequest request) {
	using Result = Window::SectionActionResult;
	if (!_inner || !fromSource(request.peer)) {
		return Result::Fallback;
	}
	const auto result = _inner->sendBotCommand(std::move(request));
	return (result == Result::Fallback) ? Result::Ignore : result;
}

Window::SectionActionResult ForeignSectionWidget::hideSingleUseKeyboard(
		FullMsgId replyToId) {
	return _inner
		? _inner->hideSingleUseKeyboard(replyToId)
		: Window::SectionActionResult::Fallback;
}

void ForeignSectionWidget::checkActivation() {
	if (_inner) {
		_inner->checkActivation();
	}
}

bool ForeignSectionWidget::contentOverlapped(const QRect &globalRect) {
	return _inner && _inner->contentOverlapped(globalRect);
}

QRect ForeignSectionWidget::floatPlayerAvailableRect() {
	return _inner
		? _inner->floatPlayerAvailableRect()
		: mapToGlobal(rect());
}

bool ForeignSectionWidget::floatPlayerHandleWheelEvent(QEvent *e) {
	return _inner && _inner->floatPlayerHandleWheelEvent(e);
}

void ForeignSectionWidget::resizeEvent(QResizeEvent *e) {
	if (_inner) {
		_inner->setGeometryWithTopMoved(
			QRect(QPoint(), size()),
			takeTopDelta());
	}
}

void ForeignSectionWidget::paintEvent(QPaintEvent *e) {
	if (animatingShow()) {
		SectionWidget::paintEvent(e);
	} else if (!_inner) {
		QPainter(this).fillRect(e->rect(), st::windowBg);
	}
}

void ForeignSectionWidget::doSetInnerFocus() {
	if (_inner) {
		_inner->setInnerFocus();
	} else {
		setFocus();
	}
}

bool ForeignSectionWidget::embeddedShowInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) {
	return _inner && _inner->showInternal(memento, params);
}

void ForeignSectionWidget::embeddedShowSection(
		std::shared_ptr<Window::SectionMemento> memento,
		const Window::SectionShow &params) {
	const auto source = _source;
	crl::on_main(this, [=] {
		if (source && (_source == source)) {
			controller()->showSection(
				std::make_shared<ForeignSectionMemento>(source, memento),
				params);
		}
	});
}

void ForeignSectionWidget::embeddedShowBack(
		const Window::SectionShow &params) {
	scheduleBack(params);
}

void ForeignSectionWidget::embeddedClearStack(
		const Window::SectionShow &params) {
	crl::on_main(this, [=] {
		controller()->clearSectionStack(params);
	});
}

} // namespace

ForeignSectionMemento::ForeignSectionMemento(
	not_null<Main::Session*> source,
	std::shared_ptr<Window::SectionMemento> inner)
: _source(source)
, _inner(std::move(inner)) {
}

Main::Session *ForeignSectionMemento::source() const {
	return _source.get();
}

not_null<Window::SectionMemento*> ForeignSectionMemento::inner() const {
	return _inner.get();
}

object_ptr<Window::SectionWidget> ForeignSectionMemento::createWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Window::Column column,
		const QRect &geometry) {
	if (column == Window::Column::Third) {
		return nullptr;
	}
	return object_ptr<ForeignSectionWidget>(
		parent,
		controller,
		source(),
		inner(),
		column,
		geometry);
}

Data::ForumTopic *ForeignSectionMemento::topicForRemoveRequests() const {
	return source() ? _inner->topicForRemoveRequests() : nullptr;
}

Data::SavedSublist *ForeignSectionMemento::sublistForRemoveRequests() const {
	return source() ? _inner->sublistForRemoveRequests() : nullptr;
}

rpl::producer<> ForeignSectionMemento::removeRequests() const {
	return source() ? _inner->removeRequests() : rpl::never<>();
}

void ShowForeignChat(
		not_null<Window::SessionController*> controller,
		not_null<History*> history,
		MsgId showAtMsgId) {
	if (const auto migrated = history->peer->migrateTo()) {
		history = migrated->owner().history(migrated);
	}
	const auto peer = history->peer;
	const auto unavailable = peer->computeUnavailableReason();
	if (!unavailable.isEmpty()) {
		controller->show(Ui::MakeInformBox(unavailable));
		return;
	}
	if (peer->isForum()
		&& !peer->useSubsectionTabs()
		&& !peer->viewForumAsMessages()) {
		const auto id = Window::SeparateId(
			Window::SeparateType::Forum,
			history);
		if (Window::CanShowSeparateWindow(id)) {
			Core::App().ensureSeparateWindowFor(id, showAtMsgId);
		}
		return;
	}
	controller->showSection(
		std::make_shared<ForeignSectionMemento>(
			&history->session(),
			std::make_shared<ChatMemento>(
				ChatViewId{ .history = history },
				showAtMsgId)),
		Window::SectionShow::Way::ClearStack);
}

} // namespace HistoryView
