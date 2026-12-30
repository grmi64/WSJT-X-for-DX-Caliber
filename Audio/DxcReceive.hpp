// Local receive-only bridge for the Windows portable preview. The audio
// thread owns everything here. No GUI, rig poll, PTT or output dependency.
#ifndef DXC_RECEIVE_HPP
#define DXC_RECEIVE_HPP
#include <QDateTime>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>
#include <QtEndian>
#include <functional>

class DxcReceive final : public QObject
{
public:
  using Deliver = std::function<void (QByteArray const&)>;
  // Request a short lease on a fresh, per-user loopback endpoint.
  static QJsonObject endpoint ()
  {
    auto const dir = qEnvironmentVariable ("LOCALAPPDATA");
    if (dir.isEmpty ()) return {};
    QFile f (dir + "/DXCaliber/receiver-v1.json");
    if (!f.open (QIODevice::ReadOnly) || f.size () > 512) return {};
    auto object = QJsonDocument::fromJson (f.read (513)).object ();
    auto key = object.value ("key").toString ().toLatin1 ();
    int port = object.value ("port").toInt ();
    if (port < 1024 || port > 65535 || key.size () != 32
        || QByteArray::fromHex (key).toHex () != key) return {};
    return object;
  }

  DxcReceive (int channel, Deliver deliver, std::function<void ()> interrupted)
    : side_ (channel == 2 ? 'B' : 'A'), deliver_ (deliver), interrupted_ (interrupted)
  {
    connect (&socket_, &QUdpSocket::readyRead, this, [this] { drain (); });
    connect (&pulse_, &QTimer::timeout, this, [this] { renew (); });
    pulse_.setInterval (250);
  }

  void start ()
  {
    if (pulse_.isActive ()) return;
    pulse_.start ();
    renew ();
  }

  void stop ()
  {
    pulse_.stop ();
    socket_.close ();
    key_.clear ();
    last_ = 0;
    age_ = -1;
  }

private:
  static qint64 now () { return QDateTime::currentMSecsSinceEpoch (); }

  void gap ()
  {
    if (!last_) return;
    ++gaps_;
    last_ = 0;
    age_ = -1;
    interrupted_ ();
  }

  void renew ()
  {
    auto const object = endpoint ();
    auto key = object.value ("key").toString ().toLatin1 ();
    int port = object.value ("port").toInt ();
    if (key != key_ || port != port_ || socket_.state () != QAbstractSocket::BoundState)
      {
        gap ();
        socket_.close ();
        if (key.isEmpty () || !socket_.bind (QHostAddress (QHostAddress::LocalHost), 0)) return;
        socket_.setSocketOption (QAbstractSocket::ReceiveBufferSizeSocketOption, 8192);
        key_ = key;
        port_ = port;
        nonce_ = QUuid::createUuid ().toRfc4122 ().toHex ().left (16);
      }
    if (last_ && now () - last_ > 350) gap ();
    QByteArray request = "DXR1 " + key_ + ' ' + nonce_ + ' ' + side_ + ' '
      + QByteArray::number (gaps_) + ' ' + QByteArray::number (age_);
    socket_.writeDatagram (request, QHostAddress (QHostAddress::LocalHost), port_);
  }

  void drain ()
  {
    // A frame contains at most 200 ms of mono S16LE at 12 kHz. The
    // timestamp measures local handoff time only, not K4 capture time.
    int budget = 32;
    while (pulse_.isActive () && socket_.hasPendingDatagrams ())
      {
        if (!budget--)
          {
            QTimer::singleShot (0, this, [this] { drain (); });
            break;
          }
        QHostAddress from;
        quint16 port = 0;
        QByteArray packet (4837, 0);
        auto n = socket_.readDatagram (packet.data (), packet.size (), &from, &port);
        if (n < 0) break;
        if (from != QHostAddress (QHostAddress::LocalHost) || port != port_
            || n < 38 || n > 4836 || n % 2 || !packet.startsWith ("DXA1")
            || packet.mid (4,16) != nonce_ || packet.at (32) != side_) continue;
        auto seq = qFromLittleEndian<quint32> (packet.constData () + 20);
        auto stamp = qFromLittleEndian<quint64> (packet.constData () + 24);
        auto time = now ();
        if (stamp > quint64 (time) || quint64 (time) - stamp > 200) { gap (); continue; }
        if (last_ && qint32 (seq - seq_) <= 0) continue;
        if (last_ && (seq != seq_ + 1u || time - last_ > 250)) gap ();
        age_ = int (quint64 (time) - stamp);
        seq_ = seq;
        last_ = time;
        deliver_ (packet.mid (36, int (n) - 36));
      }
  }

  QUdpSocket socket_;
  QTimer pulse_;
  char side_;
  Deliver deliver_;
  std::function<void ()> interrupted_;
  QByteArray key_, nonce_;
  int port_ = 0, age_ = -1;
  quint32 gaps_ = 0, seq_ = 0;
  qint64 last_ = 0;
};
#endif
