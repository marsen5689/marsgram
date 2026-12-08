/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "window/section_memento.h"

class History;

namespace Main {
class Session;
} // namespace Main

namespace HistoryView {

class ForeignSectionMemento final : public Window::SectionMemento {
public:
	ForeignSectionMemento(
		not_null<Main::Session*> source,
		std::shared_ptr<Window::SectionMemento> inner);

	object_ptr<Window::SectionWidget> createWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Window::Column column,
		const QRect &geometry) override;

	Data::ForumTopic *topicForRemoveRequests() const override;
	Data::SavedSublist *sublistForRemoveRequests() const override;
	rpl::producer<> removeRequests() const override;

	[[nodiscard]] Main::Session *source() const;
	[[nodiscard]] not_null<Window::SectionMemento*> inner() const;

private:
	const base::weak_ptr<Main::Session> _source;
	const std::shared_ptr<Window::SectionMemento> _inner;

};

void ShowForeignChat(
	not_null<Window::SessionController*> controller,
	not_null<History*> history,
	MsgId showAtMsgId = ShowAtUnreadMsgId);

} // namespace HistoryView
