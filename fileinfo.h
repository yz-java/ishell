#ifndef FILEINFO_H
#define FILEINFO_H

#include <QList>
#include <QMetaType>
#include <QString>

/**
 * 远程文件信息。
 *
 * fileType 使用下面的 RemoteFileType 枚举；符号链接不会展开成目标类型，
 * 目标类型单独保存在 targetFileType 中，避免把“指向目录的符号链接”
 * 误当成目录进行递归删除。
 */
struct FileInfo_S {
  QString filePath;

  QString fileName;

  qint64 fileSize = 0;

  // 1=文件夹 2=文件 3=符号链接 4=FIFO管道 5=套接字 6=字符设备 7=块设备
  int fileType = 0;

  // 符号链接目标的类型；非符号链接为 0
  int targetFileType = 0;

  QString permission;

  QString userOrGroup;

  QString fileNum;

  QString updateTime;
};

Q_DECLARE_METATYPE(FileInfo_S)

enum RemoteFileType {
  RemoteFileUnknown = 0,
  RemoteFileDirectory = 1,
  RemoteFileRegular = 2,
  RemoteFileSymlink = 3,
  RemoteFileFifo = 4,
  RemoteFileSocket = 5,
  RemoteFileCharDevice = 6,
  RemoteFileBlockDevice = 7
};

// 根据 chmod 风格的文件模式位判断文件类型。
int fileTypeFromMode(unsigned long mode);

// 生成 "drwxr-xr-x" 形式的权限字符串。
QString formatPermissions(unsigned long mode);

// 生成人类可读的大小，例如 "1.5 MB"。
QString formatFileSize(qint64 bytes);

// 规范化远程路径：补齐前导 '/'、折叠重复 '/'、解析 "." 和 ".."。
QString normalizeRemotePath(const QString &path);

// 返回父目录，根目录返回 "/"。
QString parentRemotePath(const QString &path);

// 拼接目录和文件名，结果经过规范化。
QString joinRemotePath(const QString &dirPath, const QString &name);

// 解析 SFTP 服务器返回的 "ls -l" 风格 longname（权限、链接数、属主/属组）。
// 解析失败返回 false，并且不修改 info。
bool parseLongEntry(const QString &longEntry, FileInfo_S *info);

// 结合文件属性与 longname 生成 FileInfo_S。
// mode 为 0 表示服务器未提供权限位，此时回退到 longname 解析。
FileInfo_S makeFileInfo(const QString &dirPath, const QString &fileName,
                        qint64 size, qint64 mtimeSecs, unsigned long mode,
                        unsigned long uid, unsigned long gid,
                        const QString &longEntry);

#endif  // FILEINFO_H
