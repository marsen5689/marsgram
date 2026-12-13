#pragma once

class ParticipantsBoxController;
class PeerData;
class PeerListContent;

namespace Window {
class SessionController;
} // namespace Window

namespace Info::Profile {

enum class MemberFilter : uchar {
	All,
	Admins,
	Bots,
	Contacts,
};

void ShowMemberFilterMenu(
	not_null<QWidget*> button,
	MemberFilter current,
	Fn<void(MemberFilter)> choose);

void ApplyMemberFilter(
	not_null<PeerListContent*> list,
	const ParticipantsBoxController &participants,
	MemberFilter filter);

void ShowMemberFilters(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer,
	not_null<PeerListContent*> list,
	const ParticipantsBoxController &participants);

} // namespace Info::Profile
