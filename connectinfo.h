#ifndef CONNECTINFO_H
#define CONNECTINFO_H
#include <QString>
#include <QJsonObject>

#ifdef WIN32
#pragma execution_character_set("utf-8")
#endif

enum class AuthType {
    Password = 1,
    PublicKey = 2
};

class ConnectInfo
{
public:
    ConnectInfo();

    int id=0;

    int parentId=0;

    QString name="";

    int port = 22;

    QString hostName="";

    QString username="";

    QString password="";

    QString publicKeyPath="";

    QString privateKeyPath="";
    //私钥密码
    QString passPhrase="";
    //1=帐号密码  2=公私钥
    int authType=1;

    QString vncUserName = "";

    QString vncPassword = "";

    int vncPort = 5900;

    QString rdpUserName = "";

    QString rdpPassword = "";

    int rdpPort = 3389;

    // 串口参数。取值不直接复用 QSerialPort 枚举，便于数据库和备份文件
    // 长期兼容；枚举转换集中在 serialconsole.cpp 中完成。
    // 串口设备名，例如 /dev/ttyUSB0、/dev/ttyACM0 或 COM3。
    QString serialPortName = "";

    int serialBaudRate = 115200;

    // 数据位：5 / 6 / 7 / 8。
    int serialDataBits = 8;

    // 校验位：0=无 1=奇 2=偶 3=标记 4=空格。
    int serialParity = 0;

    // 停止位：0=1 位 1=1.5 位 2=2 位。
    int serialStopBits = 0;

    // 流控：0=无 1=硬件(RTS/CTS) 2=软件(XON/XOFF)。
    int serialFlowControl = 0;

    // 把数据库/备份中缺失或越界的串口参数回落到可用默认值。
    void normalizeSerialSettings();

    static ConnectInfo jsonStrToConnectInfo(QString jsonStr);

    static ConnectInfo jsonObjToConnectInfo(QJsonObject obj);
};

#endif // CONNECTINFO_H
