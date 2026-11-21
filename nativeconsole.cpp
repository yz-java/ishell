#include "nativeconsole.h"

#include <QCloseEvent>
#include <QDebug>
#include <QPointer>
#include <QResizeEvent>

#include "components/connectionstatusoverlay.h"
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

  statusOverlay_ = new ConnectionStatusOverlay(this);
  statusOverlay_->setGeometry(rect());
  statusOverlay_->raise();
  connect(statusOverlay_, &ConnectionStatusOverlay::retryRequested, this,
          [this]() { startSession(); });
  connect(statusOverlay_, &ConnectionStatusOverlay::closeRequested, this,
          [this]() { emit closeRequested(); });

  terminal_->setFocus();
  startSession();
}

NativeConsole::~NativeConsole() { stopSession(); }

void NativeConsole::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  if (terminal_) {
    terminal_->setGeometry(rect());
  }
  if (statusOverlay_) {
    statusOverlay_->setGeometry(rect());
  }
}

void NativeConsole::closeEvent(QCloseEvent *event) {
  stopSession();
  event->accept();
}

QString NativeConsole::connectionLabel() const {
  const QString host = connectInfo_.hostName.trimmed();
  if (connectInfo_.username.trimmed().isEmpty()) {
    return QStringLiteral("%1:%2").arg(host).arg(connectInfo_.port);
  }
  return QStringLiteral("%1@%2:%3")
      .arg(connectInfo_.username.trimmed())
      .arg(host)
      .arg(connectInfo_.port);
}

void NativeConsole::stopSession() {
  if (statusOverlay_) {
    statusOverlay_->hideOverlay();
  }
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

void NativeConsole::startSession() {
  stopSession();
  terminal_->clearScrollback();
  statusOverlay_->showConnecting(connectionLabel());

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
  SSHClient *client = sshClient_;
  QPointer<SSHClient> clientGuard(client);

  // Applied inside open_channel() when the pty is requested.
  client->setTerminalType(TerminalSettings::instance()->termType());
  client->pty_rows = terminal_->rows();
  client->pty_cols = terminal_->columns();
  client->setChannelRequestPtySize(terminal_->rows(), terminal_->columns());

  connect(client, &SSHClient::channelDataBytes, terminal_,
          &TerminalWidget::feed, Qt::QueuedConnection);
  connect(client, &SSHClient::openChannelSuccess, this,
          [this, clientGuard]() {
            SSHClient *session = clientGuard.data();
            if (!session || sshClient_ != session) {
              return;
            }
            channelOpen_ = true;
            statusOverlay_->hideOverlay();
            terminal_->setFocus();
            // Push the size the widget settled on while the session was
            // connecting.
            session->setChannelRequestPtySize(terminal_->rows(),
                                              terminal_->columns());
          });
  connect(client, &SSHClient::errorMsg, this,
          [this, clientGuard](const QString &reason, const QString &hint,
                              const QString &detail) {
            if (!clientGuard || sshClient_ != clientGuard.data()) {
              return;
            }
            statusOverlay_->showFailure(connectionLabel(), reason, hint, detail);
          },
          Qt::QueuedConnection);
  connect(client, &SSHClient::disconnected, this,
          [this, clientGuard](const QString &reason) {
            if (!clientGuard || sshClient_ != clientGuard.data()) {
              return;
            }
            channelOpen_ = false;
            statusOverlay_->showDisconnected(connectionLabel(), reason);
          },
          Qt::QueuedConnection);

  client->start();
}
