#include "dbutil.h"
#include <QDebug>
#include "common.h"

namespace {

// 串口相关列在早期版本中不存在，升级后的数据库用 ALTER TABLE 补齐。
struct SerialColumn {
  const char *name;
  const char *definition;
};

const SerialColumn kSerialColumns[] = {
    {"serial_port", "serial_port varchar(100)"},
    {"serial_baud_rate", "serial_baud_rate int"},
    {"serial_data_bits", "serial_data_bits int"},
    {"serial_parity", "serial_parity int"},
    {"serial_stop_bits", "serial_stop_bits int"},
    {"serial_flow_control", "serial_flow_control int"},
};

bool hasColumn(QSqlDatabase &database, const QString &table,
               const QString &column) {
  QSqlQuery query(database);
  if (!query.exec(QStringLiteral("pragma table_info(%1)").arg(table))) {
    qDebug() << "Error: Fail to read table info." << query.lastError();
    return false;
  }
  while (query.next()) {
    if (query.value(1).toString().compare(column, Qt::CaseInsensitive) == 0) {
      return true;
    }
  }
  return false;
}

// 为已存在的旧数据库补列；新库在建表时已经包含这些列，这里不会重复添加。
void migrateConnectTable(QSqlDatabase &database) {
  for (const SerialColumn &column : kSerialColumns) {
    const QString name = QString::fromLatin1(column.name);
    if (hasColumn(database, QStringLiteral("connect"), name)) {
      continue;
    }
    QSqlQuery query(database);
    const QString sql =
        QStringLiteral("alter table connect add column %1")
            .arg(QString::fromLatin1(column.definition));
    if (!query.exec(sql)) {
      qDebug() << "Error: Fail to add column" << name << query.lastError();
    } else {
      qDebug() << "Column added:" << name;
    }
  }
}

}  // namespace

DBUtil* DBUtil::m_pInstance=NULL;
DBUtil::DBUtil()
{

}

DBUtil* DBUtil::GetInstance()
{
     if (m_pInstance == NULL )
         m_pInstance = new DBUtil();
     return m_pInstance;
}


void DBUtil::init(){
    if (QSqlDatabase::contains("qt_sql_default_connection"))
    {
        database = QSqlDatabase::database("qt_sql_default_connection");
    }
    else
    {
        database = QSqlDatabase::addDatabase("QSQLITE");
        QString dbName=Common::workspacePath+"ishell.db";
        database.setDatabaseName(dbName);
    }
    if (!database.open())
    {
        qDebug() << "Error: Failed to connect database." << database.lastError();
    }
    QSqlQuery sql_query;
    QString create_sql = "create table connect (id int primary key,parent_id int,auth_type int,name varchar(30), host_name varchar(100),port int,user_name varchar(100),password varchar(100),public_key_path varchar(100),private_key_path varchar(100),passPhrase varchar(100),vnc_username varchar(100),vnc_password varchar(100),vnc_port int,rdp_username varchar(100),rdp_password varchar(100),rdp_port int,serial_port varchar(100),serial_baud_rate int,serial_data_bits int,serial_parity int,serial_stop_bits int,serial_flow_control int)";
    sql_query.prepare(create_sql);
    if(!sql_query.exec())
    {
        qDebug() << "Error: Fail to create table." << sql_query.lastError();
        // 表已存在时创建会失败，此时需要为旧库补上新增的串口列。
        migrateConnectTable(database);
    }
    else
    {
        qDebug() << "Table created!";
        QSqlQuery sql_query;
        QString sql="insert into connect (id,parent_id,name) values(?,?,?)";
        sql_query.prepare(sql);
        sql_query.addBindValue(1);
        sql_query.addBindValue(0);
        sql_query.addBindValue("默认组 ");
        sql_query.exec();
    }
}
