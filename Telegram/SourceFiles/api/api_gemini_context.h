/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"

#include <QtCore/QString>
#include <vector>

class History;
class PeerData;

struct FullMsgId;

namespace Main {
class Session;
} // namespace Main

namespace Api::Gemini {

// Builds a "Sender: text" transcript of the most recent regular messages.
// When `unreadOnly` is set, only the unread tail is used (empty if none).
[[nodiscard]] QString RecentTranscript(
	not_null<History*> history,
	int limit,
	bool unreadOnly = false);

// Builds a transcript from explicitly selected message ids (sorted by id).
[[nodiscard]] QString SelectedTranscript(
	not_null<Main::Session*> session,
	const std::vector<FullMsgId> &ids);

// Extracts the first http(s) URL from arbitrary text, or an empty string.
[[nodiscard]] QString ExtractFirstUrl(const QString &text);

} // namespace Api::Gemini
