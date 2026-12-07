/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "api/api_url_text.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QTextDocument>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <memory>

namespace Api::UrlText {
namespace {

constexpr auto kMaxBytes = 2 * 1024 * 1024;
constexpr auto kMaxTextChars = 20000;
constexpr auto kTimeoutMs = 15000;

[[nodiscard]] bool IsPrivateHost(const QString &host) {
	if (host.compare(u"localhost"_q, Qt::CaseInsensitive) == 0) {
		return true;
	}
	const auto address = QHostAddress(host);
	if (address.isNull()) {
		return false;
	}
	return address.isLoopback()
		|| address.isLinkLocal()
		|| address.isSiteLocal();
}

[[nodiscard]] QString ExtractTitle(const QString &html) {
	static const auto pattern = QRegularExpression(
		u"<title[^>]*>([\\s\\S]*?)</title>"_q,
		QRegularExpression::CaseInsensitiveOption);
	const auto match = pattern.match(html);
	if (!match.hasMatch()) {
		return QString();
	}
	auto title = match.captured(1);
	title.remove(QRegularExpression(u"<[^>]+>"_q));
	return title.simplified();
}

[[nodiscard]] QString HtmlToText(const QString &html) {
	auto cleaned = html;
	static const auto scripts = QRegularExpression(
		u"<script[^>]*>[\\s\\S]*?</script>"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto styles = QRegularExpression(
		u"<style[^>]*>[\\s\\S]*?</style>"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto noscript = QRegularExpression(
		u"<noscript[^>]*>[\\s\\S]*?</noscript>"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto comments = QRegularExpression(
		u"<!--[\\s\\S]*?-->"_q);
	cleaned.remove(scripts);
	cleaned.remove(styles);
	cleaned.remove(noscript);
	cleaned.remove(comments);

	auto document = QTextDocument();
	document.setHtml(cleaned);
	auto text = document.toPlainText();
	text = text.simplified();
	return (text.size() > kMaxTextChars)
		? text.left(kMaxTextChars)
		: text;
}

} // namespace

void Fetch(const QString &url, Fn<void(Result)> done) {
	const auto finish = [done = std::move(done)](Result result) {
		done(std::move(result));
	};

	const auto parsed = QUrl(url);
	if (!parsed.isValid()
		|| (parsed.scheme() != u"http"_q && parsed.scheme() != u"https"_q)
		|| parsed.host().isEmpty()) {
		finish({ .error = u"Invalid link."_q });
		return;
	}
	if (IsPrivateHost(parsed.host())) {
		finish({ .error = u"Local links are not supported."_q });
		return;
	}

	auto manager = new QNetworkAccessManager();
	auto request = QNetworkRequest(parsed);
	request.setHeader(
		QNetworkRequest::UserAgentHeader,
		u"Mozilla/5.0 (X11; Linux x86_64) materialgram"_q);
	request.setRawHeader("Accept-Language", "en;q=0.8");
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
	request.setTransferTimeout(kTimeoutMs);
#endif

	const auto reply = manager->get(request);

	const auto timer = new QTimer(reply);
	timer->setSingleShot(true);
	timer->setInterval(kTimeoutMs);
	QObject::connect(timer, &QTimer::timeout, reply, [reply] {
		reply->abort();
	});
	timer->start();

	const auto buffer = std::make_shared<QByteArray>();
	QObject::connect(
		reply,
		&QNetworkReply::readyRead,
		reply,
		[=] {
			if (buffer->size() >= kMaxBytes) {
				reply->abort();
				return;
			}
			buffer->append(reply->readAll());
		});

	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		reply->deleteLater();
		manager->deleteLater();
		if (buffer->size() < kMaxBytes) {
			buffer->append(reply->readAll());
		}
		if (reply->error() != QNetworkReply::NoError) {
			finish({ .error = reply->errorString() });
			return;
		}
		if (buffer->size() > kMaxBytes) {
			finish({ .error = u"The page is too large."_q });
			return;
		}
		const auto contentType = reply->header(
			QNetworkRequest::ContentTypeHeader).toString();
		if (!contentType.contains(u"text/html"_q, Qt::CaseInsensitive)
			&& !contentType.contains(u"text/plain"_q, Qt::CaseInsensitive)) {
			finish({ .error = u"Unsupported content type."_q });
			return;
		}
		const auto html = QString::fromUtf8(*buffer);
		auto text = HtmlToText(html);
		if (text.isEmpty()) {
			finish({ .error = u"No readable text found on the page."_q });
			return;
		}
		finish({
			.title = ExtractTitle(html),
			.text = std::move(text),
		});
	});
}

} // namespace Api::UrlText
