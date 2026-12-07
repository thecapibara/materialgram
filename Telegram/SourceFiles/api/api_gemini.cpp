/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "api/api_gemini.h"

#include "core/application.h"
#include "core/core_settings.h"

#include <memory>
#include <algorithm>
#include <rpl/event_stream.h>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Api::Gemini {
namespace {

[[nodiscard]] QNetworkAccessManager *NetworkManager() {
	static const auto manager = new QNetworkAccessManager(&Core::App());
	return manager;
}

[[nodiscard]] QString CleanModelName(QString model) {
	if (model.startsWith(u"models/"_q)) {
		return model.mid(7);
	}
	return model;
}

[[nodiscard]] rpl::event_stream<> &UpdatedStream() {
	static rpl::event_stream<> stream;
	return stream;
}

} // namespace

rpl::producer<> Updated() {
	return UpdatedStream().events();
}

bool IsConfigured() {
	return !ApiKey().trimmed().isEmpty();
}

bool Enabled() {
	return IsConfigured()
		&& Core::App().settings().readPref<bool>(kPrefEnabled, true);
}

void SetEnabled(bool enabled) {
	Core::App().settings().writePref<bool>(kPrefEnabled, enabled);
	Core::App().saveSettingsDelayed();
	UpdatedStream().fire({});
}

bool StreamResponses() {
	return Core::App().settings().readPref<bool>(kPrefStreamResponses, true);
}

void SetStreamResponses(bool stream) {
	Core::App().settings().writePref<bool>(kPrefStreamResponses, stream);
	Core::App().saveSettingsDelayed();
	UpdatedStream().fire({});
}

QString ApiKey() {
	return Core::App().settings().readPref<QString>(kPrefApiKey).trimmed();
}

void SetApiKey(const QString &key) {
	Core::App().settings().writePref<QString>(kPrefApiKey, key.trimmed());
	Core::App().saveSettingsDelayed();
	UpdatedStream().fire({});
}

QString Model() {
	const auto saved = Core::App().settings().readPref<QString>(kPrefModel);
	return saved.isEmpty() ? QString::fromUtf8(kDefaultModel) : saved;
}

void SetModel(const QString &model) {
	Core::App().settings().writePref<QString>(kPrefModel, CleanModelName(model));
	Core::App().saveSettingsDelayed();
	UpdatedStream().fire({});
}

QString SystemPrompt() {
	return Core::App().settings().readPref<QString>(kPrefSystemPrompt);
}

void SetSystemPrompt(const QString &prompt) {
	Core::App().settings().writePref<QString>(kPrefSystemPrompt, prompt);
	Core::App().saveSettingsDelayed();
	UpdatedStream().fire({});
}

float64 Temperature() {
	const auto value = Core::App().settings().readPref<int>(kPrefTemperature, 5);
	return std::clamp(value, 0, 10) / 10.0;
}

void SetTemperature(float64 temperature) {
	const auto value = int(std::round(std::clamp(temperature, 0.0, 1.0) * 10));
	Core::App().settings().writePref<int>(kPrefTemperature, value);
	Core::App().saveSettingsDelayed();
	UpdatedStream().fire({});
}

QString TargetLanguage() {
	return Core::App().settings().readPref<QString>(kPrefTargetLanguage, u"en"_q);
}

void SetTargetLanguage(const QString &lang) {
	Core::App().settings().writePref<QString>(kPrefTargetLanguage, lang);
	Core::App().saveSettingsDelayed();
	UpdatedStream().fire({});
}

void GenerateContent(
		RequestOptions options,
		Fn<void(Response)> callback) {
	const auto key = ApiKey();
	if (key.isEmpty()) {
		if (callback) {
			callback({
				.error = u"Gemini API key is not configured."_q,
				.success = false,
			});
		}
		return;
	}

	const auto useStreaming = options.streamCallback && StreamResponses();
	const auto model = options.modelOverride.isEmpty()
		? Model()
		: CleanModelName(options.modelOverride);
	const auto urlString = useStreaming
		? u"https://generativelanguage.googleapis.com/v1beta/models/%1:streamGenerateContent?alt=sse&key=%2"_q.arg(model, key)
		: u"https://generativelanguage.googleapis.com/v1beta/models/%1:generateContent?key=%2"_q.arg(model, key);

	auto request = QNetworkRequest(QUrl(urlString));
	request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_q);

	QJsonObject root;

	// System instruction
	const auto systemPrompt = !options.systemInstruction.isEmpty()
		? options.systemInstruction
		: (options.useCustomSystemPrompt ? SystemPrompt() : QString());
	if (!systemPrompt.isEmpty()) {
		QJsonObject sysPart;
		sysPart[u"text"_q] = systemPrompt;
		QJsonArray sysParts;
		sysParts.append(sysPart);
		QJsonObject sysInstruction;
		sysInstruction[u"parts"_q] = sysParts;
		root[u"system_instruction"_q] = sysInstruction;
	}

	// Content parts
	QJsonArray parts;
	if (!options.imageBytes.isEmpty()) {
		QJsonObject inlineData;
		inlineData[u"mime_type"_q] = options.imageMimeType.isEmpty()
			? u"image/jpeg"_q
			: options.imageMimeType;
		inlineData[u"data"_q] = QString::fromUtf8(options.imageBytes.toBase64());
		QJsonObject imgPart;
		imgPart[u"inline_data"_q] = inlineData;
		parts.append(imgPart);
	}
	if (!options.prompt.isEmpty()) {
		QJsonObject textPart;
		textPart[u"text"_q] = options.prompt;
		parts.append(textPart);
	}

	QJsonObject contentObj;
	contentObj[u"role"_q] = u"user"_q;
	contentObj[u"parts"_q] = parts;

	QJsonArray contents;
	contents.append(contentObj);
	root[u"contents"_q] = contents;

	// Generation configuration
	QJsonObject genConfig;
	genConfig[u"temperature"_q] = options.temperature.value_or(Temperature());
	genConfig[u"maxOutputTokens"_q] = options.maxOutputTokens.value_or(4096);
	root[u"generationConfig"_q] = genConfig;

	// Safety settings
	static const QString categories[] = {
		u"HARM_CATEGORY_HARASSMENT"_q,
		u"HARM_CATEGORY_HATE_SPEECH"_q,
		u"HARM_CATEGORY_SEXUALLY_EXPLICIT"_q,
		u"HARM_CATEGORY_DANGEROUS_CONTENT"_q,
	};
	QJsonArray safety;
	for (const auto &category : categories) {
		QJsonObject rule;
		rule[u"category"_q] = category;
		rule[u"threshold"_q] = u"BLOCK_NONE"_q;
		safety.append(rule);
	}
	root[u"safetySettings"_q] = safety;

	const auto body = QJsonDocument(root).toJson(QJsonDocument::Compact);
	auto *reply = NetworkManager()->post(request, body);

	if (useStreaming) {
		auto streamBuffer = std::make_shared<QByteArray>();
		auto accumulatedText = std::make_shared<QString>();
		auto streamError = std::make_shared<QString>();
		const auto streamCallback = options.streamCallback;

		QObject::connect(reply, &QNetworkReply::readyRead, [reply, streamBuffer, accumulatedText, streamError, streamCallback] {
			streamBuffer->append(reply->readAll());
			while (true) {
				const auto newlinePos = streamBuffer->indexOf('\n');
				if (newlinePos < 0) {
					break;
				}
				auto line = streamBuffer->left(newlinePos).trimmed();
				streamBuffer->remove(0, newlinePos + 1);

				if (!line.startsWith("data:")) {
					continue;
				}
				const auto jsonBytes = line.mid(5).trimmed();
				if (jsonBytes.isEmpty()) {
					continue;
				}
				const auto doc = QJsonDocument::fromJson(jsonBytes);
				if (doc.object().contains(u"error"_q)) {
					const auto errObj = doc.object()[u"error"_q].toObject();
					*streamError = errObj[u"message"_q].toString();
					continue;
				}
				const auto candidates = doc.object()[u"candidates"_q].toArray();
				if (candidates.isEmpty()) {
					continue;
				}
				const auto first = candidates[0].toObject();
				const auto parts = first[u"content"_q].toObject()[u"parts"_q].toArray();
				for (const auto &part : parts) {
					const auto chunk = part.toObject()[u"text"_q].toString();
					if (!chunk.isEmpty()) {
						accumulatedText->append(chunk);
					}
				}
				if (streamCallback && !accumulatedText->isEmpty()) {
					streamCallback(*accumulatedText);
				}
			}
		});

		QObject::connect(reply, &QNetworkReply::finished, [reply, streamBuffer, accumulatedText, streamError, callback = std::move(callback)] {
			const auto status = reply->attribute(
				QNetworkRequest::HttpStatusCodeAttribute).toInt();
			reply->deleteLater();

			if (!callback) {
				return;
			}

			if (!streamBuffer->isEmpty()) {
				auto line = streamBuffer->trimmed();
				if (line.startsWith("data:")) {
					const auto jsonBytes = line.mid(5).trimmed();
					if (!jsonBytes.isEmpty()) {
						const auto doc = QJsonDocument::fromJson(jsonBytes);
						if (doc.object().contains(u"error"_q)) {
							const auto errObj = doc.object()[u"error"_q].toObject();
							*streamError = errObj[u"message"_q].toString();
						} else {
							const auto candidates = doc.object()[u"candidates"_q].toArray();
							if (!candidates.isEmpty()) {
								const auto parts = candidates[0].toObject()[u"content"_q].toObject()[u"parts"_q].toArray();
								for (const auto &part : parts) {
									accumulatedText->append(part.toObject()[u"text"_q].toString());
								}
							}
						}
					}
				}
			}

			if (status < 200 || status >= 300) {
				if (accumulatedText->isEmpty()) {
					callback({
						.error = streamError->isEmpty()
							? u"HTTP Error %1"_q.arg(status)
							: *streamError,
						.success = false,
					});
					return;
				}
			}

			if (!streamError->isEmpty() && accumulatedText->isEmpty()) {
				callback({
					.error = *streamError,
					.success = false,
				});
				return;
			}

			if (accumulatedText->isEmpty()) {
				callback({
					.error = u"Empty response content."_q,
					.success = false,
				});
				return;
			}

			callback({
				.text = accumulatedText->trimmed(),
				.success = true,
			});
		});
		return;
	}

	QObject::connect(reply, &QNetworkReply::finished, [reply, callback = std::move(callback)] {
		const auto status = reply->attribute(
			QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const auto raw = reply->readAll();
		reply->deleteLater();

		if (!callback) {
			return;
		}

		auto errorDoc = QJsonDocument::fromJson(raw);
		if (status < 200 || status >= 300 || errorDoc.object().contains(u"error"_q)) {
			const auto errObj = errorDoc.object()[u"error"_q].toObject();
			const auto msg = errObj[u"message"_q].toString();
			callback({
				.error = msg.isEmpty()
					? u"HTTP Error %1"_q.arg(status)
					: msg,
				.success = false,
			});
			return;
		}

		const auto candidates = errorDoc.object()[u"candidates"_q].toArray();
		if (candidates.isEmpty()) {
			callback({
				.error = u"No response candidates returned."_q,
				.success = false,
			});
			return;
		}

		const auto first = candidates[0].toObject();
		const auto parts = first[u"content"_q].toObject()[u"parts"_q].toArray();
		if (parts.isEmpty()) {
			callback({
				.error = u"Empty response content."_q,
				.success = false,
			});
			return;
		}

		QString resultText;
		for (const auto &part : parts) {
			resultText += part.toObject()[u"text"_q].toString();
		}

		callback({
			.text = resultText.trimmed(),
			.success = true,
		});
	});
}

void FetchModels(
		Fn<void(std::vector<ModelInfo> models, QString error)> callback) {
	const auto key = ApiKey();
	if (key.isEmpty()) {
		if (callback) {
			callback({}, u"Gemini API key is not configured."_q);
		}
		return;
	}

	const auto urlString = u"https://generativelanguage.googleapis.com/v1beta/models?key=%1"_q
		.arg(key);
	auto request = QNetworkRequest(QUrl(urlString));
	auto *reply = NetworkManager()->get(request);

	QObject::connect(reply, &QNetworkReply::finished, [reply, callback = std::move(callback)] {
		const auto status = reply->attribute(
			QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const auto raw = reply->readAll();
		reply->deleteLater();

		if (!callback) {
			return;
		}

		const auto doc = QJsonDocument::fromJson(raw);
		if (status < 200 || status >= 300 || doc.object().contains(u"error"_q)) {
			const auto errObj = doc.object()[u"error"_q].toObject();
			const auto msg = errObj[u"message"_q].toString();
			callback({}, msg.isEmpty() ? u"HTTP Error %1"_q.arg(status) : msg);
			return;
		}

		std::vector<ModelInfo> result;
		const auto models = doc.object()[u"models"_q].toArray();
		for (const auto &entry : models) {
			const auto obj = entry.toObject();
			const auto name = CleanModelName(obj[u"name"_q].toString());
			const auto displayName = obj[u"displayName"_q].toString();
			const auto description = obj[u"description"_q].toString();
			const auto methods = obj[u"supportedGenerationMethods"_q].toArray();

			bool canGenerate = false;
			for (const auto &method : methods) {
				if (method.toString() == u"generateContent"_q) {
					canGenerate = true;
					break;
				}
			}
			if (canGenerate && !name.isEmpty()) {
				result.push_back({
					.id = name,
					.displayName = displayName.isEmpty() ? name : displayName,
					.description = description,
				});
			}
		}

		callback(std::move(result), QString());
	});
}

QString SummarizePrompt(const QString &text) {
	return u"Summarize the following text briefly and clearly in the same language it is written in. Do not include any introductions, labels, or closing remarks. Return only the summary as plain text. The text to summarize:\n\n%1"_q
		.arg(text);
}

QString TranslatePrompt(
		const QString &text,
		const QString &targetLanguage) {
	return u"You are a professional translator. Translate all input text into %1 accurately and naturally, preserving the original meaning, tone, and context. Do not add explanations or comments. Just return the translated text without any introduction or closing phrases. Here is the text to translate into %1:\n\n%2"_q
		.arg(targetLanguage, text);
}

QString OcrPrompt() {
	return u"You are an OCR assistant. Extract and return only the exact text written in the image. Preserve the original language and formatting as much as possible. Do not translate, interpret, or explain the text. Output only the plain extracted text, without any introductions or extra words."_q;
}

QString DescribeImagePrompt(const QString &language) {
	return u"Describe the content of the image clearly and concisely in %1. Focus on the main objects, people, or scene. Do not add any explanations or introductions. Output only the description."_q
		.arg(language);
}

QString OcrTranslatePrompt(const QString &targetLanguage) {
	return u"You are an OCR and translation assistant. First extract the exact text visible in the image, then translate it into %1. Preserve the original meaning and tone. Output only the translated text, without the original, introductions, labels, or comments."_q
		.arg(targetLanguage);
}

QString ThesesPrompt(const QString &transcript) {
	return u"Turn the following transcript into a concise bullet list of its key theses. Use the same language as the transcript. Output only the bullet list, one thesis per line, each line starting with \"- \". Do not add introductions, labels, or closing remarks. The transcript:\n\n%1"_q
		.arg(transcript);
}

QString TranscribeThesesPrompt() {
	return u"You are an accurate speech-to-text transcriber and summarizer. Transcribe the audio, then output ONLY a concise bullet list of the key theses, one per line, each line starting with \"- \". Use the language spoken in the audio. Do not include the full transcript, introductions, or closing remarks."_q;
}

QString TldrPrompt(
		const QString &pageText,
		const QString &title) {
	const auto heading = title.trimmed().isEmpty()
		? QString()
		: u"Page title: %1\n\n"_q.arg(title.trimmed());
	return u"Summarize the following web page as a short TL;DR. Give 3-6 concise bullet points covering the most important information. Use the language of the page. Output only the bullet points, one per line, each starting with \"- \". Do not add introductions or closing remarks.\n\n%1%2"_q
		.arg(heading, pageText);
}

QString QuickRepliesPrompt(
		const QString &context,
		int count) {
	return u"You are helping the user reply in a chat. Based on the conversation below, suggest %1 short, natural replies the user could send. Use the language of the conversation. Keep each reply under 120 characters, on its own line, without numbering, quotes, or bullet markers. Output only the replies, one per line. The conversation:\n\n%2"_q
		.arg(QString::number(std::clamp(count, 2, 3)), context);
}

std::vector<QString> ParseQuickReplies(const QString &text) {
	auto result = std::vector<QString>();
	const auto lines = text.split('\n');
	for (auto line : lines) {
		auto cleaned = line.trimmed();
		while (!cleaned.isEmpty()) {
			const auto first = cleaned.front();
			if (first == u'-' || first == u'*'
				|| first == u'"' || first == u'\'') {
				cleaned.remove(0, 1);
				cleaned = cleaned.trimmed();
			} else {
				break;
			}
		}
		// Strip a leading "1." / "2)" style marker.
		const auto dot = cleaned.indexOf(u'.');
		const auto paren = cleaned.indexOf(u')');
		const auto marker = (dot > 0 && dot <= 2)
			? dot
			: (paren > 0 && paren <= 2)
			? paren
			: -1;
		if (marker > 0) {
			auto digits = true;
			for (auto i = 0; i != marker; ++i) {
				if (!cleaned[i].isDigit()) {
					digits = false;
					break;
				}
			}
			if (digits) {
				cleaned = cleaned.mid(marker + 1).trimmed();
			}
		}
		if (cleaned.size() > 120) {
			cleaned = cleaned.left(119) + u"\u2026"_q;
		}
		if (!cleaned.isEmpty()) {
			result.push_back(cleaned);
			if (int(result.size()) >= 3) {
				break;
			}
		}
	}
	return result;
}

} // namespace Api::Gemini
