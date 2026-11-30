#include "aes.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <limits>
#include <memory>

namespace {

const int kVersion = 1;
const int kMagicSize = 8;
const int kSaltSize = 16;
const int kIvSize = 12;
const int kTagSize = 16;
const int kKeySize = 32;

// magic + version + iterations + salt + iv，也是 GCM 的 AAD。
const int kAadSize = kMagicSize + 4 + 4 + kSaltSize + kIvSize;
const int kHeaderSize = kAadSize + kTagSize;

// 用于新备份的 PBKDF2 迭代次数；解密时以文件头记录的值为准。
const quint32 kDefaultIterations = 600000;
const quint32 kMinIterations = 10000;
const quint32 kMaxIterations = 5000000;

bool reportError(QString *errorMessage, const QString &message) {
  if (errorMessage) {
    *errorMessage = message;
  }
  return false;
}

void appendUint32(QByteArray &out, quint32 value) {
  out.append(static_cast<char>((value >> 24) & 0xff));
  out.append(static_cast<char>((value >> 16) & 0xff));
  out.append(static_cast<char>((value >> 8) & 0xff));
  out.append(static_cast<char>(value & 0xff));
}

quint32 readUint32(const QByteArray &data, int offset) {
  const unsigned char *p =
      reinterpret_cast<const unsigned char *>(data.constData()) + offset;
  return (static_cast<quint32>(p[0]) << 24) |
         (static_cast<quint32>(p[1]) << 16) |
         (static_cast<quint32>(p[2]) << 8) |
         static_cast<quint32>(p[3]);
}

QByteArray makeAad(const QByteArray &salt, const QByteArray &iv,
                   quint32 iterations) {
  QByteArray aad;
  aad.reserve(kAadSize);
  aad.append(QByteArrayLiteral("ISHELLBK"));
  appendUint32(aad, static_cast<quint32>(kVersion));
  appendUint32(aad, iterations);
  aad.append(salt);
  aad.append(iv);
  return aad;
}

bool deriveKey(const QString &password, const QByteArray &salt,
               quint32 iterations, QByteArray *key, QString *errorMessage) {
  key->resize(kKeySize);
  QByteArray passwordBytes = password.toUtf8();

  const int result = PKCS5_PBKDF2_HMAC(
      passwordBytes.constData(), static_cast<int>(passwordBytes.size()),
      reinterpret_cast<const unsigned char *>(salt.constData()),
      static_cast<int>(salt.size()), static_cast<int>(iterations), EVP_sha256(),
      kKeySize, reinterpret_cast<unsigned char *>(key->data()));

  if (!passwordBytes.isEmpty()) {
    OPENSSL_cleanse(passwordBytes.data(),
                    static_cast<size_t>(passwordBytes.size()));
  }

  if (result != 1) {
    key->clear();
    return reportError(errorMessage, QStringLiteral("无法派生加密密钥。"));
  }
  return true;
}

// encrypt 时 tag 为空、outTag 必填；decrypt 时 tag 为文件头中的认证标签。
bool gcmCrypt(const QByteArray &input, const QByteArray &aad,
              const QByteArray &key, const QByteArray &iv,
              const QByteArray &tag, bool encrypt, QByteArray *output,
              QByteArray *outTag, QString *errorMessage) {
  if (!output) {
    return reportError(errorMessage, QStringLiteral("内部错误：输出参数为空。"));
  }
  if (key.size() != kKeySize || iv.size() != kIvSize ||
      (encrypt && (!outTag || tag.size() != 0)) ||
      (!encrypt && tag.size() != kTagSize)) {
    return reportError(errorMessage,
                       QStringLiteral("内部错误：AES 参数无效。"));
  }
  if (input.size() > std::numeric_limits<int>::max() - EVP_MAX_BLOCK_LENGTH ||
      aad.size() > std::numeric_limits<int>::max()) {
    return reportError(errorMessage,
                       QStringLiteral("数据过大，无法使用 AES 处理。"));
  }

  output->clear();
  if (outTag) {
    outTag->clear();
  }

  const int inputSize = static_cast<int>(input.size());
  QByteArray result(inputSize + EVP_MAX_BLOCK_LENGTH, '\0');

  std::unique_ptr<EVP_CIPHER_CTX, void (*)(EVP_CIPHER_CTX *)> ctx(
      EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  if (!ctx) {
    return reportError(errorMessage,
                       QStringLiteral("无法初始化 OpenSSL 加密上下文。"));
  }

  const int mode = encrypt ? 1 : 0;
  bool ok = EVP_CipherInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr,
                              nullptr, mode) == 1;
  if (ok) {
    ok = EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, kIvSize,
                             nullptr) == 1;
  }
  if (ok) {
    ok = EVP_CipherInit_ex(
             ctx.get(), nullptr, nullptr,
             reinterpret_cast<const unsigned char *>(key.constData()),
             reinterpret_cast<const unsigned char *>(iv.constData()), mode) == 1;
  }

  // GCM 的 AAD 不产生输出，按 OpenSSL 约定把 out 传 nullptr。
  int aadWritten = 0;
  if (ok && !aad.isEmpty()) {
    ok = EVP_CipherUpdate(
             ctx.get(), nullptr, &aadWritten,
             reinterpret_cast<const unsigned char *>(aad.constData()),
             static_cast<int>(aad.size())) == 1;
  }

  int written = 0;
  if (ok && inputSize > 0) {
    ok = EVP_CipherUpdate(
             ctx.get(), reinterpret_cast<unsigned char *>(result.data()),
             &written, reinterpret_cast<const unsigned char *>(input.constData()),
             inputSize) == 1;
  }

  if (ok && !encrypt) {
    ok = EVP_CIPHER_CTX_ctrl(
             ctx.get(), EVP_CTRL_GCM_SET_TAG, kTagSize,
             const_cast<char *>(tag.constData())) == 1;
  }

  int finalWritten = 0;
  if (ok) {
    ok = EVP_CipherFinal_ex(
             ctx.get(),
             reinterpret_cast<unsigned char *>(result.data()) + written,
             &finalWritten) == 1;
  }

  if (ok && encrypt) {
    QByteArray generatedTag(kTagSize, '\0');
    ok = EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, kTagSize,
                             generatedTag.data()) == 1;
    if (ok) {
      *outTag = generatedTag;
    }
  }

  if (!ok) {
    OPENSSL_cleanse(result.data(), static_cast<size_t>(result.size()));
    if (encrypt) {
      return reportError(errorMessage,
                         QStringLiteral("OpenSSL AES-GCM 加密失败。"));
    }
    return reportError(errorMessage,
                       QStringLiteral("密码错误或备份文件已损坏。"));
  }

  result.resize(written + finalWritten);
  *output = result;
  return true;
}

}  // namespace

bool AES::encrypt(const QByteArray &plaintext, const QString &password,
                  QByteArray *ciphertext, QString *errorMessage) {
  if (!ciphertext) {
    return reportError(errorMessage, QStringLiteral("内部错误：输出参数为空。"));
  }
  ciphertext->clear();

  QByteArray salt(kSaltSize, '\0');
  QByteArray iv(kIvSize, '\0');
  if (RAND_bytes(reinterpret_cast<unsigned char *>(salt.data()),
                 static_cast<int>(salt.size())) != 1 ||
      RAND_bytes(reinterpret_cast<unsigned char *>(iv.data()),
                 static_cast<int>(iv.size())) != 1) {
    return reportError(errorMessage,
                       QStringLiteral("无法生成随机盐值或 IV。"));
  }

  QByteArray key;
  if (!deriveKey(password, salt, kDefaultIterations, &key, errorMessage)) {
    return false;
  }

  const QByteArray aad = makeAad(salt, iv, kDefaultIterations);
  QByteArray body;
  QByteArray tag;
  const bool ok = gcmCrypt(plaintext, aad, key, iv, QByteArray(), true, &body,
                           &tag, errorMessage);

  OPENSSL_cleanse(key.data(), static_cast<size_t>(key.size()));
  if (!ok) {
    return false;
  }

  QByteArray blob = aad;
  blob.append(tag);
  blob.append(body);
  *ciphertext = blob;
  return true;
}

bool AES::decrypt(const QByteArray &ciphertext, const QString &password,
                  QByteArray *plaintext, QString *errorMessage) {
  if (!plaintext) {
    return reportError(errorMessage, QStringLiteral("内部错误：输出参数为空。"));
  }
  plaintext->clear();

  if (ciphertext.size() < kHeaderSize) {
    return reportError(errorMessage,
                       QStringLiteral("备份文件格式无效或已损坏。"));
  }
  if (ciphertext.left(kMagicSize) != QByteArrayLiteral("ISHELLBK")) {
    return reportError(errorMessage,
                       QStringLiteral("不是有效的 ishell 备份文件。"));
  }

  const quint32 version = readUint32(ciphertext, kMagicSize);
  if (version != static_cast<quint32>(kVersion)) {
    return reportError(errorMessage,
                       QStringLiteral("不支持的备份文件版本。"));
  }

  const quint32 iterations = readUint32(ciphertext, kMagicSize + 4);
  if (iterations < kMinIterations || iterations > kMaxIterations) {
    return reportError(errorMessage,
                       QStringLiteral("备份文件参数无效或已损坏。"));
  }

  const QByteArray salt =
      ciphertext.mid(kMagicSize + 8, kSaltSize);
  const QByteArray iv =
      ciphertext.mid(kMagicSize + 8 + kSaltSize, kIvSize);
  const QByteArray tag =
      ciphertext.mid(kMagicSize + 8 + kSaltSize + kIvSize, kTagSize);
  const QByteArray aad = ciphertext.left(kAadSize);
  const QByteArray body = ciphertext.mid(kHeaderSize);

  QByteArray key;
  if (!deriveKey(password, salt, iterations, &key, errorMessage)) {
    return false;
  }

  QByteArray plain;
  const bool ok = gcmCrypt(body, aad, key, iv, tag, false, &plain, nullptr,
                           errorMessage);

  OPENSSL_cleanse(key.data(), static_cast<size_t>(key.size()));
  if (!ok) {
    return false;
  }

  *plaintext = plain;
  return true;
}
