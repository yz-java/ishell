#include "nativeconsole.h"

#include <QCloseEvent>
#include <QDebug>
#include <QResizeEvent>

#include "sshclient.h"
#include "terminal/terminalsettings.h"
#include "terminal/termwidget.h"

NativeConsole::NativeConsole(QWidget *parent, ConnectInfo *info)
    : QWidget(parent), connectInfo_(*info) {
  setAttribute(Qt::WA_DeleteOnClose);
  setProperty("type", "ssh");

  terminal_ = new TerminalWidget(this);
  terminal_->setGeometry(rect());
  terminal_->setTerminalFont(TerminalSettings::instance()->font());
  terminal_->setScrollbackLimit(TerminalSettings::instance()->scrollbackLines());
  terminal_->setColorScheme(TerminalSettings::instance()->foregroundColor(),
                            TerminalSettings::instance()->backgroundColor());
  connect(TerminalSettings::instance(), &TerminalSettings::fontChanged, terminal_,
          [this](const QFont &font) { terminal_->setTerminalFont(font); });
  connect(TerminalSettings::instance(), &TerminalSettings::scrollbackLinesChanged,
          terminal_, [this](int lines) { terminal_->setScrollbackLimit(lines); });
  connect(TerminalSettings::instance(), &TerminalSettings::colorsChanged, terminal_,
          [this](const QColor &foreground, const QColor &background) {
            terminal_->setColorScheme(foreground, background);
          });
  connect(TerminalSettings::instance(), &TerminalSettings::termTypeChanged, this,
          [this](const QString &term) {
            // The value is read in SSHClient::open_channel(); updating it here
            // still takes effect if the pty request has not been sent yet.
            if (sshClient_) {
              sshClient_->setTerminalType(term);
            }
          });

  connect(terminal_, &TerminalWidget::input, this, [this](const QByteArray &bytes) {
    if (sshClient_) {
      sshClient_->writeBytes(bytes);
    }
  });
  connect(terminal_, &TerminalWidget::sizeChanged, this, [this](int columns, int rows) {
    if (sshClient_) {
      // Queued inside SSHClient, so it is applied once the channel exists and
      // never touches libssh2 from the GUI thread.
      sshClient_->setChannelRequestPtySize(rows, columns);
    }
  });
  connect(terminal_, &TerminalWidget::titleChanged, this,
          [this](const QString &title) { setWindowTitle(title); });

  terminal_->setFocus();
  startSession();
}

NativeConsole::~NativeConsole() { stopSession(); }

void NativeConsole::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  if (terminal_) {
    terminal_->setGeometry(rect());
  }
}

void NativeConsole::closeEvent(QCloseEvent *event) {
  stopSession();
  event->accept();
}

void NativeConsole::stopSession() {
  if (!sshClient_) {
    return;
  }
  SSHClient *client = sshClient_;
  sshClient_ = nullptr;
  channelOpen_ = false;
  client->stop();
  client->wait(2000);
  delete client;
}

void NativeConsole::appendNotice(const QString &text, const char *color) {
  if (!terminal_) {
    return;
  }
  QByteArray line = "\r\n\x1b[";
  line += color;
  line += "m";
  line += text.toUtf8();
  line += "\x1b[0m\r\n";
  terminal_->feed(line);
}

void NativeConsole::startSession() {
  stopSession();
  terminal_->clearScrollback();

  if (connectInfo_.authType == 2) {
    sshClient_ = new SSHClient(
        connectInfo_.hostName, QString::number(connectInfo_.port),
        connectInfo_.username, connectInfo_.publicKeyPath,
        connectInfo_.privateKeyPath, connectInfo_.passPhrase);
  } else {
    sshClient_ = new SSHClient(connectInfo_.hostName,
                               QString::number(connectInfo_.port),
                               connectInfo_.username, connectInfo_.password);
  }

  // Applied inside open_channel() when the pty is requested.
  sshClient_->setTerminalType(TerminalSettings::instance()->termType());
  sshClient_->pty_rows = terminal_->rows();
  sshClient_->pty_cols = terminal_->columns();
  sshClient_->setChannelRequestPtySize(terminal_->rows(), terminal_->columns());

  connect(sshClient_, &SSHClient::channelDataBytes, terminal_,
          &TerminalWidget::feed, Qt::QueuedConnection);
  connect(sshClient_, &SSHClient::openChannelSuccess, this, [this]() {
    channelOpen_ = true;
    // Push the size the widget settled on while the session was connecting.
    if (sshClient_) {
      sshClient_->setChannelRequestPtySize(terminal_->rows(),
                                           terminal_->columns());
    }
  });
  connect(sshClient_, &SSHClient::errorMsg, this,
          [this](const QString &message) { appendNotice(message, "31"); },
          Qt::QueuedConnection);
  connect(sshClient_, &SSHClient::disconnected, this,
          [this]() {
            channelOpen_ = false;
            appendNotice(QStringLiteral("连接已关闭，可重新打开该会话"), "31");
          },
          Qt::QueuedConnection);

  appendNotice(QStringLiteral("正在连接 %1:%2 ...")
                   .arg(connectInfo_.hostName)
                   .arg(connectInfo_.port),
               "36");
  sshClient_->start();
}
