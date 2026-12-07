/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "export/output/export_output_encrypted.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRandomGenerator>

#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <vector>

namespace Export {
namespace Output {
namespace {

constexpr char kMagic[5] = { 'M', 'G', 'B', 'K', '1' };
constexpr auto kMagicSize = 5;
constexpr auto kVersion = uchar(1);
constexpr auto kIterations = 150000;
constexpr auto kSaltSize = 16;
constexpr auto kNonceSize = 16;
constexpr auto kMacSize = 32;
constexpr auto kChunkSize = 64 * 1024;

using EvpPtr = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
using HmacPtr = std::unique_ptr<HMAC_CTX, decltype(&HMAC_CTX_free)>;

void FillRandom(unsigned char *data, int size) {
	auto generator = QRandomGenerator::system();
	for (auto i = 0; i != size; i += 4) {
		const auto value = generator->generate();
		const auto chunk = std::min(4, size - i);
		std::memcpy(data + i, &value, chunk);
	}
}

void AppendBE32(QByteArray &to, quint32 value) {
	to.append(char((value >> 24) & 0xFF));
	to.append(char((value >> 16) & 0xFF));
	to.append(char((value >> 8) & 0xFF));
	to.append(char(value & 0xFF));
}

void AppendBE64(QByteArray &to, quint64 value) {
	for (auto shift = 56; shift >= 0; shift -= 8) {
		to.append(char((value >> shift) & 0xFF));
	}
}

[[nodiscard]] Result Error(const QString &path) {
	return Result(Result::Type::Error, path);
}

struct Streamer {
	QFile *file = nullptr;
	EVP_CIPHER_CTX *cipher = nullptr;
	HMAC_CTX *hmac = nullptr;
	bool ok = true;

	void write(const char *data, int size) {
		if (!ok || size <= 0) {
			return;
		}
		auto buffer = std::vector<unsigned char>(size + EVP_MAX_BLOCK_LENGTH);
		auto outSize = 0;
		if (EVP_EncryptUpdate(
				cipher,
				buffer.data(),
				&outSize,
				reinterpret_cast<const unsigned char*>(data),
				size) != 1) {
			ok = false;
			return;
		}
		if (outSize > 0) {
			HMAC_Update(
				hmac,
				buffer.data(),
				outSize);
			if (file->write(
					reinterpret_cast<const char*>(buffer.data()),
					outSize) != outSize) {
				ok = false;
			}
		}
	}

	void write(const QByteArray &data) {
		write(data.constData(), int(data.size()));
	}
};

[[nodiscard]] std::vector<QString> CollectFiles(const QString &folder) {
	auto result = std::vector<QString>();
	auto iterator = QDirIterator(
		folder,
		QDir::Files | QDir::NoDotAndDotDot,
		QDirIterator::Subdirectories);
	while (iterator.hasNext()) {
		result.push_back(iterator.next());
	}
	std::sort(result.begin(), result.end());
	return result;
}

} // namespace

Result CreateEncryptedBackup(
		const QString &folder,
		const QString &targetFile,
		const QString &passphrase) {
	if (passphrase.isEmpty()) {
		return Error(folder);
	}

	auto out = QFile(targetFile);
	QDir().mkpath(QFileInfo(targetFile).absolutePath());
	if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return Error(targetFile);
	}

	auto salt = std::array<unsigned char, kSaltSize>();
	auto nonce = std::array<unsigned char, kNonceSize>();
	FillRandom(salt.data(), kSaltSize);
	FillRandom(nonce.data(), kNonceSize);

	auto derived = std::array<unsigned char, 64>();
	const auto utf8 = passphrase.toUtf8();
	if (PKCS5_PBKDF2_HMAC(
			utf8.constData(),
			utf8.size(),
			salt.data(),
			kSaltSize,
			kIterations,
			EVP_sha256(),
			64,
			derived.data()) != 1) {
		return Error(targetFile);
	}

	auto header = QByteArray(kMagic, kMagicSize);
	header.append(char(kVersion));
	AppendBE32(header, quint32(kIterations));
	header.append(
		reinterpret_cast<const char*>(salt.data()),
		kSaltSize);
	header.append(
		reinterpret_cast<const char*>(nonce.data()),
		kNonceSize);

	auto cipher = EvpPtr(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
	auto hmac = HmacPtr(HMAC_CTX_new(), &HMAC_CTX_free);
	if (!cipher || !hmac) {
		return Error(targetFile);
	}
	if (EVP_EncryptInit_ex(
			cipher.get(),
			EVP_aes_256_ctr(),
			nullptr,
			derived.data(),
			nonce.data()) != 1) {
		return Error(targetFile);
	}
	if (HMAC_Init_ex(
			hmac.get(),
			derived.data() + 32,
			32,
			EVP_sha256(),
			nullptr) != 1) {
		return Error(targetFile);
	}

	if (out.write(header) != header.size()) {
		return Error(targetFile);
	}
	HMAC_Update(
		hmac.get(),
		reinterpret_cast<const unsigned char*>(header.constData()),
		header.size());

	auto streamer = Streamer{
		.file = &out,
		.cipher = cipher.get(),
		.hmac = hmac.get(),
		.ok = true,
	};

	const auto root = QDir(folder);
	const auto files = CollectFiles(folder);
	for (const auto &absolute : files) {
		auto relative = root.relativeFilePath(absolute);
		relative.replace('\\', '/');
		const auto pathUtf8 = relative.toUtf8();

		auto file = QFile(absolute);
		if (!file.open(QIODevice::ReadOnly)) {
			return Error(absolute);
		}
		const auto size = quint64(file.size());

		auto entry = QByteArray();
		AppendBE32(entry, quint32(pathUtf8.size()));
		entry.append(pathUtf8);
		AppendBE64(entry, size);
		streamer.write(entry);

		while (!file.atEnd()) {
			const auto chunk = file.read(kChunkSize);
			if (chunk.isEmpty() && file.error() != QFile::NoError) {
				return Error(absolute);
			}
			streamer.write(chunk);
		}
		if (!streamer.ok) {
			return Error(targetFile);
		}
	}

	// End-of-archive marker.
	auto end = QByteArray();
	AppendBE32(end, 0);
	streamer.write(end);
	if (!streamer.ok) {
		return Error(targetFile);
	}

	auto finalBuffer = std::vector<unsigned char>(EVP_MAX_BLOCK_LENGTH);
	auto finalSize = 0;
	if (EVP_EncryptFinal_ex(
			cipher.get(),
			finalBuffer.data(),
			&finalSize) != 1) {
		return Error(targetFile);
	}
	if (finalSize > 0) {
		HMAC_Update(hmac.get(), finalBuffer.data(), finalSize);
		if (out.write(
				reinterpret_cast<const char*>(finalBuffer.data()),
				finalSize) != finalSize) {
			return Error(targetFile);
		}
	}

	auto mac = std::array<unsigned char, kMacSize>();
	auto macSize = 0u;
	if (HMAC_Final(hmac.get(), mac.data(), &macSize) != 1
		|| macSize != kMacSize) {
		return Error(targetFile);
	}
	if (out.write(
			reinterpret_cast<const char*>(mac.data()),
			kMacSize) != kMacSize) {
		return Error(targetFile);
	}
	if (!out.flush()) {
		return Error(targetFile);
	}
	out.close();

	return Result::Success();
}

} // namespace Output
} // namespace Export
