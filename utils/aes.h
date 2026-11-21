#ifndef AES_H
#define AES_H

#include <QByteArray>
#include <QString>

// ishell 备份文件加密。
//
// 备份格式 v1：
//   magic "ISHELLBK" | version u32 BE | PBKDF2 iterations u32 BE |
//   salt 16 字节 | iv 12 字节 | tag 16 字节 | ciphertext
//
// 密钥由密码经 PBKDF2-HMAC-SHA256 派生（每次随机 salt），正文使用
// AES-256-GCM 认证加密（每次随机 IV）。magic、版本、迭代次数、salt 和 IV
// 作为 GCM 附加认证数据（AAD），因此头部被篡改也会导致解密失败。
class AES {
 public:
  // 成功返回 true，结果写入 ciphertext / plaintext。
  // 失败返回 false；errorMessage 非空时写入可展示的错误原因。
  static bool encrypt(const QByteArray &plaintext, const QString &password,
                      QByteArray *ciphertext, QString *errorMessage = nullptr);

  static bool decrypt(const QByteArray &ciphertext, const QString &password,
                      QByteArray *plaintext, QString *errorMessage = nullptr);
};

#endif  // AES_H
