/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "base/weak_ptr.h"

class History;

namespace Core::Privacy {

// A chat is considered risky when a mistake would be visible to a stranger:
// the very first message in a chat, or a private chat with a non-contact.
[[nodiscard]] bool IsRiskyChat(not_null<History*> history);

// Guards outgoing sends behind a confirmation dialog. Once the user
// confirms, further sends to the same chat are allowed for a short window,
// so slow-mode / payment retries don't prompt repeatedly.
class SendConfirmation {
public:
	// Returns true when the caller may proceed immediately.
	// Returns false when a confirmation dialog was shown; the caller must
	// return and let the dialog re-invoke the send path.
	bool check(not_null<History*> history, Fn<void()> proceed);

private:
	base::weak_ptr<History> _confirmed;
	qint64 _confirmedUntil = 0;
};

} // namespace Core::Privacy
