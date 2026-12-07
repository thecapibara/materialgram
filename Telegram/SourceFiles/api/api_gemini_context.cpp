/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "api/api_gemini_context.h"

#include "data/data_msg_id.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"

#include <QtCore/QRegularExpression>

#include <algorithm>

namespace Api::Gemini {

QString RecentTranscript(
		not_null<History*> history,
		int limit,
		bool unreadOnly) {
	auto maxItems = std::max(1, limit);
	if (unreadOnly) {
		const auto unread = history->unreadCount();
		if (unread <= 0) {
			return QString();
		}
		maxItems = std::min(maxItems, unread);
	}

	auto items = std::vector<not_null<HistoryItem*>>();
	const auto wanted = std::max(maxItems * 2, maxItems);
	for (auto i = history->blocks.size(); i > 0; --i) {
		const auto &block = history->blocks[i - 1];
		for (auto j = block->messages.size(); j > 0; --j) {
			const auto item = block->messages[j - 1]->data();
			if (!item->isRegular()) {
				continue;
			}
			if (item->originalText().text.isEmpty()) {
				continue;
			}
			items.push_back(item);
			if (int(items.size()) >= wanted) {
				break;
			}
		}
		if (int(items.size()) >= wanted) {
			break;
		}
	}
	if (items.empty()) {
		return QString();
	}

	std::sort(items.begin(), items.end(), [](not_null<HistoryItem*> a, not_null<HistoryItem*> b) {
		return a->id().bare < b->id().bare;
	});
	if (int(items.size()) > maxItems) {
		items.erase(items.begin(), items.end() - maxItems);
	}

	auto lines = QStringList();
	lines.reserve(int(items.size()));
	for (const auto item : items) {
		const auto text = item->originalText().text.trimmed();
		if (text.isEmpty()) {
			continue;
		}
		const auto sender = item->from()->name();
		lines.push_back(sender.isEmpty()
			? text
			: (sender + u": "_q + text));
	}
	return lines.join('\n');
}

QString SelectedTranscript(
		not_null<Main::Session*> session,
		const std::vector<FullMsgId> &ids) {
	auto items = std::vector<not_null<HistoryItem*>>();
	items.reserve(ids.size());
	for (const auto &id : ids) {
		if (const auto item = session->data().message(id)) {
			if (item->isRegular() && !item->originalText().text.isEmpty()) {
				items.push_back(item);
			}
		}
	}
	if (items.empty()) {
		return QString();
	}

	std::sort(items.begin(), items.end(), [](not_null<HistoryItem*> a, not_null<HistoryItem*> b) {
		return a->id().bare < b->id().bare;
	});

	auto lines = QStringList();
	lines.reserve(int(items.size()));
	for (const auto item : items) {
		const auto text = item->originalText().text.trimmed();
		const auto sender = item->from()->name();
		lines.push_back(sender.isEmpty()
			? text
			: (sender + u": "_q + text));
	}
	return lines.join('\n');
}

QString ExtractFirstUrl(const QString &text) {
	static const auto pattern = QRegularExpression(
		u"https?://[^\\s<>\"']+"_q,
		QRegularExpression::CaseInsensitiveOption);
	const auto match = pattern.match(text);
	return match.hasMatch() ? match.captured(0) : QString();
}

} // namespace Api::Gemini
