#include "Audio/DxcReceive.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QThread>
#include <cstdio>

#define CHECK(c) do { if (!(c)) { std::fprintf (stderr, "Failed at line %d\n", __LINE__); return 1; } } while (0)

int main (int argc, char ** argv)
{
  QCoreApplication app (argc, argv);
  QTemporaryDir dir;
  CHECK (dir.isValid () && QDir (dir.path ()).mkdir ("DXCaliber"));
  qputenv ("LOCALAPPDATA", dir.path ().toLocal8Bit ());
  QUdpSocket source;
  QHostAddress host (QHostAddress::LocalHost);
  CHECK (source.bind (host, 0));
  QFile out (dir.filePath ("DXCaliber/receiver-v1.json"));
  CHECK (out.open (QIODevice::WriteOnly));
  QByteArray key (32, 'a');
  out.write ("{\"key\":\"" + key + "\",\"port\":" + QByteArray::number (source.localPort ()) + "}");
  out.close ();
  QByteArray received;
  int gaps = 0;
  DxcReceive rx (2, [&] (QByteArray const& p) { received += p; }, [&] { ++gaps; });
  rx.start ();
  auto wait = [] (std::function<bool ()> done) {
    QElapsedTimer t;
    t.start ();
    while (!done () && t.elapsed () < 1800) { QCoreApplication::processEvents (); QThread::msleep (1); }
    return done ();
  };
  CHECK (wait ([&] { return source.hasPendingDatagrams (); }));
  QByteArray request (128, 0);
  quint16 client;
  auto n = source.readDatagram (request.data (), request.size (), nullptr, &client);
  auto fields = request.left (int (n)).split (' ');
  CHECK (fields.size () == 6 && fields[0] == "DXR1" && fields[1] == key
         && fields[2].size () == 16 && fields[3] == "B" && fields[5] == "-1");
  auto send = [&] (char side, quint32 seq, int delay = 0) {
    QByteArray data = "DXA1" + fields[2] + QByteArray (12, 0) + side + QByteArray (3, 0) + "abcd";
    qToLittleEndian<quint32> (seq, data.data () + 20);
    qToLittleEndian<quint64> (QDateTime::currentMSecsSinceEpoch () - delay, data.data () + 24);
    source.writeDatagram (data, host, client);
  };
  send ('A', 1);
  send ('B', 1, 800);
  send ('B', 2);
  send ('B', 2);
  send ('B', 1);
  send ('B', 4);
  CHECK (wait ([&] {return received.size () >= 8;}));
  CHECK (received == "abcdabcd" && gaps == 1);
  CHECK (wait ([&] {return gaps == 2;}));
  send ('B', 5);
  CHECK (wait ([&] {return received.size () == 12;}));
  rx.stop ();
  return 0;
}
