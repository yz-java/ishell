#include "backupandrecoverydialog.h"
#include "common.h"
#include "components/confirmdialog.h"
#include "db/connectdao.h"
#include "ui_backupandrecoverydialog.h"
#include "utils/aes.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QSaveFile>
#include <QStringList>
#include <QUuid>
#include "components/messagedialog.h"

namespace {

const qint64 kMaxKeyFileSize = 1024 * 1024;  // 1 MiB，密钥文件通常只有几 KiB

const QFileDevice::Permissions kDirectoryPermissions =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
const QFileDevice::Permissions kPrivateFilePermissions =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner;
const QFileDevice::Permissions kPublicFilePermissions =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup |
    QFileDevice::ReadOther;

struct BackupKeyMaterial {
  QString publicKeyName;
  QString privateKeyName;
  QByteArray publicKeyData;
  QByteArray privateKeyData;
};

struct BackupEntry {
  ConnectInfo info;
  BackupKeyMaterial keys;
};

struct BackupOptions {
  bool sshPassword = true;
  bool passPhrase = true;
  bool keyFiles = true;
};

QString assetLabel(const ConnectInfo &info) {
  QString label = info.name.trimmed();
  if (label.isEmpty()) {
    label = info.hostName.trimmed();
  }
  if (label.isEmpty()) {
    label = QStringLiteral("未命名连接");
  }
  return label;
}

void addKeyWarning(QStringList *warnings, const ConnectInfo &info,
                   const QString &path, const QString &reason) {
  if (!warnings) {
    return;
  }
  warnings->append(
      QStringLiteral("%1：%2（%3）").arg(assetLabel(info), path, reason));
}

// 把公钥/私钥文件内容写入 JSON：路径照旧保留，另存文件名和 base64 内容。
// 读取失败不阻断备份，只记录警告，由调用方提示用户。
void appendKeyFile(QJsonObject &obj, const ConnectInfo &info,
                   const QString &path, const char *nameKey,
                   const char *contentKey, QStringList *warnings) {
  if (path.trimmed().isEmpty()) {
    return;
  }

  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    addKeyWarning(warnings, info, path,
                  QStringLiteral("无法读取：%1").arg(file.errorString()));
    return;
  }

  const qint64 size = file.size();
  if (size <= 0) {
    addKeyWarning(warnings, info, path, QStringLiteral("文件为空"));
    return;
  }
  if (size > kMaxKeyFileSize) {
    addKeyWarning(warnings, info, path,
                  QStringLiteral("文件超过 1 MiB，已跳过"));
    return;
  }

  const QByteArray data = file.readAll();
  if (file.error() != QFileDevice::NoError || data.size() != size) {
    addKeyWarning(warnings, info, path,
                  QStringLiteral("读取失败：%1").arg(file.errorString()));
    return;
  }

  obj.insert(nameKey, QFileInfo(path).fileName());
  obj.insert(contentKey, QString::fromLatin1(data.toBase64()));
}

QString backupFilePath(const QString &directory) {
  return QDir(directory).filePath(QStringLiteral("ishell_backup.data"));
}

QByteArray toJsonBytes(const QList<ConnectInfo> &list,
                       const BackupOptions &options, QStringList *warnings) {
  QJsonArray array;
  for (const ConnectInfo &info : list) {
    QJsonObject obj;
    obj.insert("id", info.id);
    obj.insert("parentId", info.parentId);
    obj.insert("name", info.name);
    obj.insert("port", info.port);
    obj.insert("hostName", info.hostName);
    obj.insert("username", info.username);
    if (options.sshPassword) {
      obj.insert("password", info.password);
    }
    obj.insert("authType", info.authType);
    obj.insert("publicKeyPath", info.publicKeyPath);
    obj.insert("privateKeyPath", info.privateKeyPath);
    if (options.passPhrase) {
      obj.insert("passPhrase", info.passPhrase);
    }
    obj.insert("vncUserName", info.vncUserName);
    obj.insert("vncPassword", info.vncPassword);
    obj.insert("vncPort", info.vncPort);
    obj.insert("rdpUserName", info.rdpUserName);
    obj.insert("rdpPassword", info.rdpPassword);
    obj.insert("rdpPort", info.rdpPort);
    obj.insert("serialPortName", info.serialPortName);
    obj.insert("serialBaudRate", info.serialBaudRate);
    obj.insert("serialDataBits", info.serialDataBits);
    obj.insert("serialParity", info.serialParity);
    obj.insert("serialStopBits", info.serialStopBits);
    obj.insert("serialFlowControl", info.serialFlowControl);

    if (options.keyFiles) {
      appendKeyFile(obj, info, info.publicKeyPath, "publicKeyName",
                    "publicKeyContent", warnings);
      appendKeyFile(obj, info, info.privateKeyPath, "privateKeyName",
                    "privateKeyContent", warnings);
    }

    array.append(obj);
  }

  QJsonDocument document;
  document.setArray(array);
  return document.toJson(QJsonDocument::Compact);
}

// 读取并用密码解密备份文件，再校验 JSON 结构。AES-256-GCM 会验证认证
// 标签，密码错误或正文/头部被篡改时 AES::decrypt 会直接失败；这里再检查
// JSON 结构，避免把其他数据误认为有效备份。
bool loadBackupDocument(const QString &filePath, const QString &password,
                        QJsonDocument *document, QString *errorMessage) {
  if (!document) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("内部错误：输出参数为空。");
    }
    return false;
  }

  QFile file(filePath);
  if (!file.open(QIODevice::ReadOnly)) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("无法打开备份文件：\n%1").arg(filePath);
    }
    return false;
  }

  const QByteArray encrypted = file.readAll();
  if (encrypted.isEmpty()) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("备份文件为空。");
    }
    return false;
  }

  QByteArray plaintext;
  if (!AES::decrypt(encrypted, password, &plaintext, errorMessage)) {
    return false;
  }

  QJsonParseError parseError;
  const QJsonDocument parsed = QJsonDocument::fromJson(plaintext, &parseError);
  if (parseError.error != QJsonParseError::NoError ||
      (!parsed.isObject() && !parsed.isArray())) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("备份内容无效或已损坏。");
    }
    return false;
  }

  *document = parsed;
  return true;
}

BackupKeyMaterial keyMaterialFromJson(const QJsonObject &obj) {
  BackupKeyMaterial material;

  material.publicKeyName = obj.value("publicKeyName").toString();
  if (material.publicKeyName.isEmpty()) {
    material.publicKeyName =
        QFileInfo(obj.value("publicKeyPath").toString()).fileName();
  }
  material.privateKeyName = obj.value("privateKeyName").toString();
  if (material.privateKeyName.isEmpty()) {
    material.privateKeyName =
        QFileInfo(obj.value("privateKeyPath").toString()).fileName();
  }

  const QString publicContent = obj.value("publicKeyContent").toString();
  if (!publicContent.isEmpty()) {
    material.publicKeyData = QByteArray::fromBase64(publicContent.toLatin1());
  }
  const QString privateContent = obj.value("privateKeyContent").toString();
  if (!privateContent.isEmpty()) {
    material.privateKeyData = QByteArray::fromBase64(privateContent.toLatin1());
  }
  return material;
}

BackupEntry entryFromJson(const QJsonObject &obj) {
  BackupEntry entry;
  entry.info = ConnectInfo::jsonObjToConnectInfo(obj);
  entry.keys = keyMaterialFromJson(obj);
  return entry;
}

QString safeKeyFileName(const QString &name, const QString &fallback) {
  QString result = QFileInfo(name).fileName().trimmed();
  if (result.isEmpty() || result == QStringLiteral(".") ||
      result == QStringLiteral("..")) {
    result = fallback;
  }

  // 备份可能来自其他平台，去掉 Windows 不允许的文件名字符。
  const QString invalid = QStringLiteral("\\/:*?\"<>|");
  for (int i = 0; i < result.size(); ++i) {
    if (invalid.contains(result.at(i))) {
      result[i] = QLatin1Char('_');
    }
  }
  return result;
}

bool writeKeyFile(const QString &dirPath, const QString &fileName,
                  const QByteArray &data, bool privateKey,
                  QString *targetPath, QString *errorMessage) {
  const QString path = QDir(dirPath).filePath(fileName);
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("无法写入密钥文件：\n%1").arg(path);
    }
    return false;
  }

  const qint64 written = file.write(data);
  if (written != static_cast<qint64>(data.size()) || !file.commit()) {
    if (errorMessage) {
      *errorMessage = QStringLiteral("写入密钥文件失败：\n%1").arg(path);
    }
    return false;
  }

  QFile::setPermissions(path, privateKey ? kPrivateFilePermissions
                                         : kPublicFilePermissions);
  if (targetPath) {
    *targetPath = path;
  }
  return true;
}

// 把备份里的密钥内容恢复到 ~/.ishell/keys/<uuid>/，并把连接里的路径
// 指向恢复后的文件。恢复前先准备所有密钥，失败时不会动数据库。
bool prepareKeyFiles(BackupEntry *entry, QString *errorMessage) {
  if (!entry) {
    return false;
  }
  const BackupKeyMaterial &keys = entry->keys;
  if (keys.publicKeyData.isEmpty() && keys.privateKeyData.isEmpty()) {
    return true;
  }

  const QString keyRoot =
      QDir(Common::workspacePath).filePath(QStringLiteral("keys"));
  if (!QDir().mkpath(keyRoot)) {
    if (errorMessage) {
      *errorMessage =
          QStringLiteral("无法创建密钥目录：\n%1").arg(keyRoot);
    }
    return false;
  }
  QFile::setPermissions(keyRoot, kDirectoryPermissions);

  QString assetId = QUuid::createUuid().toString();
  assetId.remove(QLatin1Char('{')).remove(QLatin1Char('}'));
  const QString assetDir = QDir(keyRoot).filePath(assetId);
  if (!QDir().mkpath(assetDir)) {
    if (errorMessage) {
      *errorMessage =
          QStringLiteral("无法创建密钥目录：\n%1").arg(assetDir);
    }
    return false;
  }
  QFile::setPermissions(assetDir, kDirectoryPermissions);

  if (!keys.publicKeyData.isEmpty()) {
    const QString dir = QDir(assetDir).filePath(QStringLiteral("public"));
    if (!QDir().mkpath(dir)) {
      if (errorMessage) {
        *errorMessage = QStringLiteral("无法创建密钥目录：\n%1").arg(dir);
      }
      return false;
    }
    QFile::setPermissions(dir, kDirectoryPermissions);

    QString targetPath;
    if (!writeKeyFile(dir,
                      safeKeyFileName(keys.publicKeyName,
                                      QStringLiteral("id_rsa.pub")),
                      keys.publicKeyData, false, &targetPath, errorMessage)) {
      return false;
    }
    entry->info.publicKeyPath = targetPath;
  }

  if (!keys.privateKeyData.isEmpty()) {
    const QString dir = QDir(assetDir).filePath(QStringLiteral("private"));
    if (!QDir().mkpath(dir)) {
      if (errorMessage) {
        *errorMessage = QStringLiteral("无法创建密钥目录：\n%1").arg(dir);
      }
      return false;
    }
    QFile::setPermissions(dir, kDirectoryPermissions);

    QString targetPath;
    if (!writeKeyFile(dir,
                      safeKeyFileName(keys.privateKeyName,
                                      QStringLiteral("id_rsa")),
                      keys.privateKeyData, true, &targetPath, errorMessage)) {
      return false;
    }
    entry->info.privateKeyPath = targetPath;
  }

  return true;
}

// 数组形式的备份按 parentId 重建分组和资源，避免依赖旧数据库 id。
bool importEntries(const QList<BackupEntry> &entries, bool clearExisting,
                   QString *errorMessage) {
  QList<BackupEntry> prepared = entries;

  for (BackupEntry &entry : prepared) {
    if (entry.info.parentId != 0 && !prepareKeyFiles(&entry, errorMessage)) {
      return false;
    }
  }

  QMap<int, QList<BackupEntry>> childrenByParent;
  QList<BackupEntry> groupEntries;
  for (const BackupEntry &entry : prepared) {
    if (entry.info.parentId == 0) {
      groupEntries.append(entry);
    } else {
      childrenByParent[entry.info.parentId].append(entry);
    }
  }

  if (clearExisting) {
    ConnectDao::GetInstance()->deleteAll();
  }

  for (BackupEntry group : groupEntries) {
    ConnectInfo groupInfo = group.info;
    const int oldGroupId = groupInfo.id;
    if (!ConnectDao::GetInstance()->addConnectInfo(&groupInfo)) {
      if (errorMessage) {
        *errorMessage =
            QStringLiteral("写入分组“%1”失败。").arg(assetLabel(groupInfo));
      }
      return false;
    }

    const int newGroupId = groupInfo.id;
    const QList<BackupEntry> children = childrenByParent.value(oldGroupId);
    for (BackupEntry child : children) {
      ConnectInfo childInfo = child.info;
      childInfo.parentId = newGroupId;
      if (!ConnectDao::GetInstance()->addConnectInfo(&childInfo)) {
        if (errorMessage) {
          *errorMessage =
              QStringLiteral("写入资源“%1”失败。").arg(assetLabel(childInfo));
        }
        return false;
      }
    }
  }

  return true;
}

bool importSingleEntry(BackupEntry entry, bool clearExisting,
                       QString *errorMessage) {
  if (entry.info.parentId != 0 && !prepareKeyFiles(&entry, errorMessage)) {
    return false;
  }

  if (clearExisting) {
    ConnectDao::GetInstance()->deleteAll();
  }
  if (!ConnectDao::GetInstance()->addConnectInfo(&entry.info)) {
    if (errorMessage) {
      *errorMessage =
          QStringLiteral("写入资源“%1”失败。").arg(assetLabel(entry.info));
    }
    return false;
  }
  return true;
}

}  // namespace

BackupAndRecoveryDialog::BackupAndRecoveryDialog(QWidget *parent)
    : QDialog(parent), ui(new Ui::BackupAndRecoveryDialog) {
  ui->setupUi(this);
  setWindowTitle("备份-恢复");
  setWindowFlags(windowFlags() & ~Qt::WindowMaximizeButtonHint);
  // 界面改由布局管理器排版，固定尺寸取布局建议值，避免截断或留白。
  setFixedSize(qMax(530, sizeHint().width()), sizeHint().height());
}

BackupAndRecoveryDialog::~BackupAndRecoveryDialog() { delete ui; }

// 备份选择按钮
void BackupAndRecoveryDialog::on_pushButton_clicked() {
  const QString directory = QFileDialog::getExistingDirectory(
      this, tr("选择备份位置"), nullptr, QFileDialog::DontUseNativeDialog);
  if (!directory.isEmpty()) {
    ui->backupPath->setText(directory);
  }
}

// 恢复选择按钮
void BackupAndRecoveryDialog::on_pushButton_2_clicked() {
  QString filePath =
      QFileDialog::getOpenFileName(this, tr("选择文件恢复"), "", tr("*"), 0,
                                   QFileDialog::DontUseNativeDialog);
  ui->recoveryFilePath->setText(filePath);
}

void BackupAndRecoveryDialog::on_backupButton_clicked() {
  const QString backupDirectory = ui->backupPath->text().trimmed();
  if (backupDirectory.isEmpty()) {
    MessageDialog::warning(this, "提示", "请选择备份目录");
    return;
  }
  QStringList included;
  if (ui->backupSshPasswordCheck->isChecked()) {
    included << QStringLiteral("SSH 密码");
  }
  if (ui->backupPassPhraseCheck->isChecked()) {
    included << QStringLiteral("私钥口令");
  }
  if (ui->backupKeyFilesCheck->isChecked()) {
    included << QStringLiteral("密钥文件内容");
  }
  if (!included.isEmpty()) {
    MessageDialog::warning(
        this, "安全提示",
        QStringLiteral("备份文件将包含：%1。\n"
                       "VNC / RDP 密码始终包含在备份中。\n"
                       "请使用强密码，并妥善保管备份文件。")
            .arg(included.join(QStringLiteral("、"))));
  } else {
    MessageDialog::information(
        this, "提示",
        "本次备份不包含 SSH 密码、私钥口令或密钥文件内容；\n"
        "VNC / RDP 密码仍会包含在备份中。");
  }
  ConfirmDialog *confirmDialog = new ConfirmDialog(this, "请输入密码", "确定");
  confirmDialog->setPasswordMode(true);
  confirmDialog->show();
  connect(confirmDialog, &ConfirmDialog::confirmEditEvent,
          [=](QString input) { backupFile(input); });
}

void BackupAndRecoveryDialog::on_recoveryButton_clicked() {
  QString recoveryPath = ui->recoveryFilePath->text();
  if (recoveryPath.isEmpty()) {
    MessageDialog::warning(this, "提示", "请选择恢复文件");
    return;
  }
  ConfirmDialog *confirmDialog = new ConfirmDialog(this, "请输入密码", "确定");
  confirmDialog->setPasswordMode(true);
  confirmDialog->show();
  connect(confirmDialog, &ConfirmDialog::confirmEditEvent,
          [=](QString input) { recovery(input); });
}

void BackupAndRecoveryDialog::on_appendRecoveryButton_clicked() {
  QString recoveryPath = ui->recoveryFilePath->text();
  if (recoveryPath.isEmpty()) {
    MessageDialog::warning(this, "提示", "请选择恢复文件");
    return;
  }
  ConfirmDialog *confirmDialog = new ConfirmDialog(this, "请输入密码", "确定");
  confirmDialog->setPasswordMode(true);
  confirmDialog->show();
  connect(confirmDialog, &ConfirmDialog::confirmEditEvent,
          [=](QString input) { appendRecovery(input); });
}

bool BackupAndRecoveryDialog::backupFile(QString password) {
  const QList<ConnectInfo> infos =
      ConnectDao::GetInstance()->getConnectInfos();

  BackupOptions options;
  options.sshPassword = ui->backupSshPasswordCheck->isChecked();
  options.passPhrase = ui->backupPassPhraseCheck->isChecked();
  options.keyFiles = ui->backupKeyFilesCheck->isChecked();

  QStringList keyWarnings;
  const QByteArray data = toJsonBytes(infos, options, &keyWarnings);

  QByteArray encrypted;
  QString error;
  if (!AES::encrypt(data, password, &encrypted, &error)) {
    MessageDialog::warning(this, "备份失败", error);
    return false;
  }

  const QString backupDirectory = ui->backupPath->text().trimmed();
  if (backupDirectory.isEmpty()) {
    MessageDialog::warning(this, "备份失败", "请选择备份目录。");
    return false;
  }
  if (!QFileInfo(backupDirectory).isDir()) {
    MessageDialog::warning(
        this, "备份失败",
        QStringLiteral("备份目录不存在或不可用：\n%1").arg(backupDirectory));
    return false;
  }

  // 输入框始终保存目录，目标文件名只在这里拼接一次，避免重复点击
  // “备份”时不断追加 /ishell_backup.data。
  const QString backupPath = backupFilePath(backupDirectory);
  // 先写临时文件再原子替换，避免写失败时丢掉已有的备份。
  QSaveFile file(backupPath);
  if (!file.open(QIODevice::WriteOnly)) {
    MessageDialog::warning(
        this, "备份失败",
        QStringLiteral("无法写入备份文件：\n%1").arg(backupPath));
    return false;
  }

  const qint64 written = file.write(encrypted);
  if (written != static_cast<qint64>(encrypted.size()) || !file.commit()) {
    MessageDialog::warning(
        this, "备份失败",
        QStringLiteral("写入备份文件失败：\n%1").arg(backupPath));
    return false;
  }

  MessageDialog::success(
      this, "提示", QStringLiteral("备份完成：\n%1").arg(backupPath));
  if (!keyWarnings.isEmpty()) {
    MessageDialog::warning(
        this, "部分密钥文件未备份",
        QStringLiteral("以下密钥文件无法读取，未包含在备份中：\n\n%1")
            .arg(keyWarnings.join(QLatin1Char('\n'))));
  }
  return true;
}

bool BackupAndRecoveryDialog::recovery(QString password) {
  const QString recoveryFilePath = ui->recoveryFilePath->text();

  QJsonDocument document;
  QString error;
  if (!loadBackupDocument(recoveryFilePath, password, &document, &error)) {
    MessageDialog::warning(this, "恢复失败", error);
    return false;
  }

  if (document.isObject()) {
    BackupEntry entry = entryFromJson(document.object());
    if (!importSingleEntry(entry, true, &error)) {
      MessageDialog::warning(this, "恢复失败", error);
      return false;
    }
  } else if (document.isArray()) {
    const QJsonArray array = document.array();
    QList<BackupEntry> entries;
    for (const QJsonValue &value : array) {
      if (value.isObject()) {
        entries.append(entryFromJson(value.toObject()));
      }
    }
    if (entries.size() != array.size() || entries.isEmpty()) {
      MessageDialog::warning(this, "恢复失败",
                           "备份内容无效或没有可恢复的资产。");
      return false;
    }
    if (!importEntries(entries, true, &error)) {
      MessageDialog::warning(this, "恢复失败", error);
      return false;
    }
  }

  MessageDialog::success(this, "提示", "恢复完成");
  return true;
}

bool BackupAndRecoveryDialog::appendRecovery(QString password) {
  const QString recoveryFilePath = ui->recoveryFilePath->text();

  QJsonDocument document;
  QString error;
  if (!loadBackupDocument(recoveryFilePath, password, &document, &error)) {
    MessageDialog::warning(this, "恢复失败", error);
    return false;
  }

  if (document.isObject()) {
    BackupEntry entry = entryFromJson(document.object());
    if (!importSingleEntry(entry, false, &error)) {
      MessageDialog::warning(this, "恢复失败", error);
      return false;
    }
  } else if (document.isArray()) {
    const QJsonArray array = document.array();
    QList<BackupEntry> entries;
    for (const QJsonValue &value : array) {
      if (value.isObject()) {
        entries.append(entryFromJson(value.toObject()));
      }
    }
    if (entries.size() != array.size() || entries.isEmpty()) {
      MessageDialog::warning(this, "恢复失败",
                           "备份内容无效或没有可恢复的资产。");
      return false;
    }
    if (!importEntries(entries, false, &error)) {
      MessageDialog::warning(this, "恢复失败", error);
      return false;
    }
  }

  MessageDialog::success(this, "提示", "恢复完成");
  return true;
}
