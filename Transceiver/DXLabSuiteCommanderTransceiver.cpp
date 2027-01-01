#include "DXLabSuiteCommanderTransceiver.hpp"
#include "RigDiagnosticReport.hpp"

#include <QRegularExpression>

#include <QTcpSocket>
#include <QRegularExpression>
#include <QLocale>
#include <QThread>
#include <QDateTime>
#ifdef DXC_WINDOWS_RX
#include <cmath>
#include <QtEndian>
#endif

#include "qt_helpers.hpp"
#include "Network/NetworkServerLookup.hpp"

#include "moc_DXLabSuiteCommanderTransceiver.cpp"

namespace
{
  char const * const commander_transceiver_name {"DX Lab Suite Commander"};

  QString map_mode (Transceiver::MODE mode)
  {
    switch (mode)
      {
      case Transceiver::AM: return "AM";
      case Transceiver::CW: return "CW";
      case Transceiver::CW_R: return "CW-R";
      case Transceiver::USB: return "USB";
      case Transceiver::LSB: return "LSB";
      case Transceiver::FSK: return "RTTY";
      case Transceiver::FSK_R: return "RTTY-R";
      case Transceiver::DIG_L: return "DATA-L";
      case Transceiver::DIG_U: return "DATA-U";
      case Transceiver::FM:
      case Transceiver::DIG_FM:
        return "FM";
      default: break;
      }
    return "USB";
  }
}

void DXLabSuiteCommanderTransceiver::register_transceivers (logger_type * /*logger*/,
                                                            TransceiverFactory::Transceivers * registry,
                                                            unsigned id)
{
  (*registry)[commander_transceiver_name] = TransceiverFactory::Capabilities {id, TransceiverFactory::Capabilities::network, true};
}

DXLabSuiteCommanderTransceiver::DXLabSuiteCommanderTransceiver (logger_type * logger,
                                                                std::unique_ptr<TransceiverBase> wrapped,
                                                                QString const& address, bool use_for_ptt,
                                                                int poll_interval, QObject * parent)
  : PollingTransceiver {logger, poll_interval, parent}
  , wrapped_ {std::move (wrapped)}
  , use_for_ptt_ {use_for_ptt}
  , server_ {address}
  , commander_ {nullptr}
{
}

int DXLabSuiteCommanderTransceiver::do_start ()
{
  CAT_TRACE ("starting");
  if (wrapped_) wrapped_->start (0);

  auto server_details = network_server_lookup (server_, 52002u, QHostAddress::LocalHost, QAbstractSocket::IPv4Protocol);

  if (!commander_)
    {
      commander_ = new QTcpSocket {this}; // QObject takes ownership
    }

  commander_->connectToHost (std::get<0> (server_details), std::get<1> (server_details));
  if (!commander_->waitForConnected ())
    {
      CAT_ERROR ("failed to connect" << commander_->errorString ());
      throw error {tr ("Failed to connect to DX Lab Suite Commander\n") + commander_->errorString ()};
    }

  // sleeps here are to ensure Commander has actually queried the rig
  // rather than returning cached data which maybe stale or simply
  // read backs of not yet committed values, the 2s delays are
  // arbitrary but hopefully enough as the actual time required is rig
  // and Commander setting dependent
  int resolution {0};
  QThread::msleep (2000);
  auto reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
  if (0 == reply.indexOf ("<CmdFreq:"))
    {
      auto f = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
      if (f && !(f % 10))
        {
          auto test_frequency = f - f % 100 + 55;
          auto f_string = frequency_to_string (test_frequency);
          auto params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
          simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
          QThread::msleep (2000);
          reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
          if (0 == reply.indexOf ("<CmdFreq:"))
            {
              auto new_frequency = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
              switch (static_cast<Radio::FrequencyDelta> (new_frequency - test_frequency))
                {
                case -5: resolution = -1; break;  // 10Hz truncated
                case 5: resolution = 1; break;    // 10Hz rounded
                case -15: resolution = -2; break; // 20Hz truncated
                case -55: resolution = -2; break; // 100Hz truncated
                case 45: resolution = 2; break;   // 100Hz rounded
                }
              if (1 == resolution)      // may be 20Hz rounded
                {
                  test_frequency = f - f % 100 + 51;
                  f_string = frequency_to_string (test_frequency);
                  params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
                  simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
                  QThread::msleep (2000);
                  reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
                  new_frequency = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
                  if (9 == static_cast<Radio::FrequencyDelta> (new_frequency - test_frequency))
                    {
                      resolution = 2;   // 20Hz rounded
                    }
                }
              f_string = frequency_to_string (f);
              params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
              simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
            }
        }
    }
  else
    {
      CAT_ERROR ("get frequency unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly reading frequency: ") + reply};
    }

  do_poll ();
  return resolution;
}

void DXLabSuiteCommanderTransceiver::do_stop ()
{
#ifdef DXC_WINDOWS_RX
  dxc_output_.clear ();
  dxc_frame_ = 0;
#endif
  if (commander_)
    {
      commander_->close ();
      delete commander_, commander_ = nullptr;
    }

  if (wrapped_) wrapped_->stop ();
  CAT_TRACE ("stopped");
}

#ifdef DXC_WINDOWS_RX
// The companion supplies one period of a fixed 1 kHz sine at -30 dBFS.
// DXC validates the exact PCM, applies a short envelope and owns the USB
// handle. There is no general audio stream or new ordinary TX path.
void DXLabSuiteCommanderTransceiver::dxcAudioRoute (QString output)
{
  if (!commander_ || !commander_->peerAddress ().isLoopback ()
      || commander_->state () != QAbstractSocket::ConnectedState || !use_for_ptt_) return;
  auto const encoded = output.toUtf8 ().toBase64 ();
  if (encoded.size () > 216) output.clear ();
  if (output == dxc_output_) return;
  dxc_frame_ = 0;
  dxc_output_ = output;
  auto const value = output.isEmpty () ? QByteArray {} : encoded;
  auto const field = QByteArray ("<output:") + QByteArray::number (value.size ()) + ">" + value;
  auto const frame = QByteArray ("<command:13>DxcAudioRoute<parameters:") + QByteArray::number (field.size ()) + ">" + field;
  if (commander_->write (frame) != frame.size ()) commander_->abort ();
  else commander_->flush ();
}

// Stage exactly one generated waveform on the existing verified loopback
// connection. No normal PTT, GET/SET or decoder automation can arm it.
namespace {
  QByteArray testField (QByteArray name, QByteArray value)
  {
    return "<" + name + ":" + QByteArray::number (value.size ()) + ">" + value;
  }
}
void DXLabSuiteCommanderTransceiver::dxcFtFrame (qint64 created, quint64 dial, int offset, bool even,
                                                QByteArray message, QByteArray tones, QByteArray samples)
{
  auto const age = QDateTime::currentMSecsSinceEpoch () - created;
  if (!commander_ || !commander_->peerAddress ().isLoopback () || !use_for_ptt_
      || commander_->state () != QAbstractSocket::ConnectedState || dxc_output_.isEmpty ()
      || age < 0 || age > 1000 || state ().ptt () || state ().split ()
      || state ().mode () != DIG_U || !dial || dial != state ().frequency ()
      || message.isEmpty () || message.size () > 37 || tones.size () != 79
      || samples.size () != 606720 * 2 || offset < 200 || offset > 3000)
    {
      Q_EMIT dxcFtNotice (tr ("Check local DXC CAT, USB test output, Main A DATA-A and Split off."));
      return;
    }
  auto const params = testField ("id", QByteArray::number (created))
    + testField ("hz", QByteArray::number (dial)) + testField ("offset", QByteArray::number (offset))
    + testField ("even", even ? "1" : "0") + testField ("text", message.toBase64 ())
    + testField ("tones", tones);
  auto const frame = testField ("command", "DxcFtFrame") + testField ("parameters", params) + samples;
  if (commander_->write (frame) != frame.size ())
    {
      commander_->abort ();
      Q_EMIT dxcFtNotice (tr ("CAT disconnected. Check DXC and prepare again."));
      return;
    }
  dxc_frame_ = created;
  commander_->flush ();
  Q_EMIT dxcFtNotice (tr ("Check %1 at %2 Hz in DXC → Transmit readiness. No PTT requested.")
                      .arg (QString::fromLatin1 (message)).arg (offset));
}

void DXLabSuiteCommanderTransceiver::dxcFtWatch (qint64 created, bool valid)
{
  if (!dxc_frame_ || created != dxc_frame_ || !commander_) return;
  auto const frame = testField ("command", valid ? "DxcFtWatch" : "DxcFtCancel")
    + testField ("parameters", testField ("id", QByteArray::number (created)));
  if (!valid) dxc_frame_ = 0;
  if (commander_->write (frame) != frame.size ()) commander_->abort ();
  else commander_->flush ();
}

void DXLabSuiteCommanderTransceiver::dxcAudioHold (qint64 pressed)
{
  if (dxc_output_.isEmpty ())
    {
      Q_EMIT dxcTestNotice (tr ("Choose your USB output and enable K4 TEST audio in Settings > Audio."));
      return;
    }
  dxcGesture (true, pressed, true);
}

void DXLabSuiteCommanderTransceiver::dxcTestPtt (bool down, qint64 pressed)
{
  dxcGesture (down, pressed, false);
}

void DXLabSuiteCommanderTransceiver::dxcGesture (bool down, qint64 pressed, bool audio)
{
  if (!use_for_ptt_ || !commander_ || !commander_->peerAddress ().isLoopback ()
      || commander_->state () != QAbstractSocket::ConnectedState)
    {
      Q_EMIT dxcTestNotice (tr ("Connect to DXC on this PC using CAT."));
      return;
    }
  auto const elapsed = QDateTime::currentMSecsSinceEpoch () - pressed;
  if (down && (elapsed < 0 || elapsed > 350 || state ().ptt () || state ().split ()
               || state ().mode () != DIG_U || !state ().frequency ()))
    {
      Q_EMIT dxcTestNotice (tr ("Test blocked. Check DATA, Split off and the current CAT dial."));
      return;
    }
  // Private, one-way test messages. Ordinary CmdTX is never used. DXC
  // separately requires an armed session, matching dial and live K4 TEST.
  auto const command = audio ? QStringLiteral ("DxcAudioHold")
                             : down ? QStringLiteral ("DxcTestHold") : QStringLiteral ("DxcTestEnd");
  auto const param = [] (QString name, QString value) {
    return QStringLiteral ("<%1:%2>%3").arg (name).arg (value.size ()).arg (value);
  };
  auto fields = param ("gesture", QString::number (pressed));
  if (down) fields += param ("hz", QString::number (state ().frequency ()));
  if (audio)
    {
      QByteArray pcm;
      for (int i = 0; i < 48; ++i)
        {
          auto const sample = qToLittleEndian<qint16> (static_cast<qint16> (
            std::lround (1036. * std::sin (6.283185307179586 * i / 48.))));
          pcm.append (reinterpret_cast<char const *> (&sample), sizeof sample);
        }
      fields += param ("pcm", QString::fromLatin1 (pcm.toBase64 ()));
    }
  auto const frame = (param ("command", command) + param ("parameters", fields)).toLatin1 ();
  if (commander_->write (frame) != frame.size ())
    {
      commander_->abort ();
      Q_EMIT dxcTestNotice (tr ("CAT error. Verify RX on the K4 now."));
      return;
    }
  commander_->flush ();
  Q_EMIT dxcTestNotice (down ? tr ("Test requested. Check TX testing in DXC. Release to stop.")
                             : tr ("Released. Verify RX in DXC and on the K4."));
}
#endif

void DXLabSuiteCommanderTransceiver::do_ptt (bool on)
{
#ifdef DXC_WINDOWS_RX
  // A normal PTT request must never bypass the isolated test control.
  if (on) throw error {tr ("Normal PTT is disabled in this preview.")};
#endif
  CAT_TRACE (on << ' ' << state ());
  if (use_for_ptt_)
    {
      simple_command (on  ? "<command:5>CmdTX<parameters:0>" : "<command:5>CmdRX<parameters:0>");

      bool tx {!on};
      auto start = QDateTime::currentMSecsSinceEpoch ();
      // we must now wait for Tx on the rig, we will wait a short while
      // before bailing out
      while (tx != on && QDateTime::currentMSecsSinceEpoch () - start < 1000)
        {
          auto reply = command_with_reply ("<command:9>CmdSendTx<parameters:0>");
          if (0 == reply.indexOf ("<CmdTX:"))
            {
              auto state = reply.mid (reply.indexOf ('>') + 1);
              if ("ON" == state)
                {
                  tx = true;
                }
              else if ("OFF" == state)
                {
                  tx = false;
                }
              else
                {
                  CAT_ERROR ("unexpected TX state" << state);
                  throw error {tr ("DX Lab Suite Commander sent an unrecognised TX state: ") + state};
                }
            }
          else
            {
              CAT_ERROR ("get TX unexpected response" << reply);
              throw error {tr ("DX Lab Suite Commander didn't respond correctly polling TX status: ") + reply};
            }
          if (tx != on) QThread::msleep (10); // don't thrash Commander
        }
      update_PTT (tx);
      if (tx != on)
        {
          CAT_ERROR ("rig failed to respond to PTT: " << on);
          throw error {tr ("Transceiver did not respond to PTT On/Off quickly enough; \n"
                           "reduce DX Lab Suite Commander's 'Command Interval' setting \n"
                           "or contact DXLab support at DXLab@groups.io.")};
      }
    }
  else
    {
      Q_ASSERT (wrapped_);
      TransceiverState new_state {wrapped_->state ()};
      new_state.ptt (on);
      wrapped_->set (new_state, 0);
      update_PTT (on);
    }
}

bool DXLabSuiteCommanderTransceiver::frequency_readback_expected (RigFrequency::Path path, Frequency target) const
{
  return !state ().ptt () && (path == RigFrequency::Path::Rx || target);
}

void DXLabSuiteCommanderTransceiver::do_frequency (Frequency f, MODE m, bool /*no_ignore*/)
{
  CAT_TRACE (f << ' ' << state ());
  auto f_string = frequency_to_string (f);
  // DXC checks the mode *after* the K4 recalls the destination band.
  // A DATA reading on the old band cannot establish the new band's mode.
#ifdef DXC_WINDOWS_RX
  bool const request_data = m == DIG_U && commander_ && commander_->peerAddress ().isLoopback ();
#else
  bool const request_data = false;
#endif
  if (UNK != m && (request_data || m != get_mode ()))
    {
      auto m_string = map_mode (m);
      auto params =  ("<xcvrfreq:%1>" + f_string + "<xcvrmode:%2>" + m_string + "<preservesplitanddual:1>Y").arg (f_string.size ()).arg (m_string.size ());
      simple_command (("<command:14>CmdSetFreqMode<parameters:%1>" + params).arg (params.size ()));
      update_mode (m);
    }
  else
    {
      auto params =  ("<xcvrfreq:%1>" + f_string).arg (f_string.size ());
      simple_command (("<command:10>CmdSetFreq<parameters:%1>" + params).arg (params.size ()));
    }
  update_rx_frequency (f);
}

void DXLabSuiteCommanderTransceiver::do_tx_frequency (Frequency tx, MODE mode, bool /*no_ignore*/)
{
  CAT_TRACE (tx << ' ' << state ());
  if (tx)
    {
      auto f_string = frequency_to_string (tx);
      auto params = ("<xcvrfreq:%1>" + f_string + "<SuppressDual:1>Y").arg (f_string.size ());
      if (UNK == mode)
        {
          params += "<SuppressModeChange:1>Y";
        }
      simple_command (("<command:11>CmdQSXSplit<parameters:%1>" + params).arg (params.size ()));
    }
  else
    {
      simple_command ("<command:8>CmdSplit<parameters:8><1:3>off");
    }
  update_split (tx);
  update_other_frequency (tx);
}

void DXLabSuiteCommanderTransceiver::do_mode (MODE m)
{
  CAT_TRACE (m << ' ' << state ());
  auto m_string = map_mode (m);
  auto params =  ("<1:%1>" + m_string).arg (m_string.size ());
  simple_command (("<command:10>CmdSetMode<parameters:%1>" + params).arg (params.size ()));
  update_mode (m);
}

void DXLabSuiteCommanderTransceiver::do_poll ()
{
  auto reply = command_with_reply ("<command:10>CmdGetFreq<parameters:0>");
  if (0 == reply.indexOf ("<CmdFreq:"))
    {
      auto f = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
      if (f)
        {
          if (!state ().ptt ()) // Commander is not reliable on frequency
                                // polls while transmitting
            {
              update_rx_frequency (f);
            }
        }
    }
  else
    {
      CAT_ERROR ("get frequency unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly polling frequency: ") + reply};
    }

  if (state ().split ())
    {
      reply = command_with_reply ("<command:12>CmdGetTXFreq<parameters:0>");
      if (0 == reply.indexOf ("<CmdTXFreq:"))
        {
          auto f = string_to_frequency (reply.mid (reply.indexOf ('>') + 1));
          if (f)
            {
              if (!state ().ptt ()) // Commander is not reliable on frequency
                                // polls while transmitting
                {
                  update_other_frequency (f);
                }
            }
        }
      else
        {
          CAT_ERROR ("get tx frequency unexpected response" << reply);
          throw error {tr ("DX Lab Suite Commander didn't respond correctly polling TX frequency: ") + reply};
        }
    }

  reply = command_with_reply ("<command:12>CmdSendSplit<parameters:0>");
  if (0 == reply.indexOf ("<CmdSplit:"))
    {
      auto split = reply.mid (reply.indexOf ('>') + 1);
      if ("ON" == split)
        {
          update_split (true);
        }
      else if ("OFF" == split)
        {
          update_split (false);
        }
      else
        {
          CAT_ERROR ("unexpected split state" << split);
          throw error {tr ("DX Lab Suite Commander sent an unrecognised split state: ") + split};
        }
    }
  else
    {
      CAT_ERROR ("get split mode unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly polling split status: ") + reply};
    }

  get_mode ();
}

auto DXLabSuiteCommanderTransceiver::get_mode () -> MODE
{
  MODE m {UNK};
  auto reply = command_with_reply ("<command:11>CmdSendMode<parameters:0>");
  if (0 == reply.indexOf ("<CmdMode:"))
    {
      auto mode = reply.mid (reply.indexOf ('>') + 1);
      if ("AM" == mode)
        {
          m = AM;
        }
      else if ("CW" == mode)
        {
          m = CW;
        }
      else if ("CW-R" == mode)
        {
          m = CW_R;
        }
      else if ("FM" == mode || "WBFM" == mode)
        {
          m = FM;
        }
      else if ("LSB" == mode)
        {
          m = LSB;
        }
      else if ("USB" == mode)
        {
          m = USB;
        }
      else if ("RTTY" == mode)
        {
          m = FSK;
        }
      else if ("RTTY-R" == mode)
        {
          m = FSK_R;
        }
      else if ("PKT" == mode || "DATA-L" == mode || "Data-L" == mode || "DIGL" == mode)
        {
          m = DIG_L;
        }
      else if ("PKT-R" == mode || "DATA-U" == mode || "Data-U" == mode || "DIGU" == mode)
        {
          m = DIG_U;
        }
      else
        {
          CAT_ERROR ("unexpected mode name" << mode);
          throw error {tr ("DX Lab Suite Commander sent an unrecognised mode: \"") + mode + '"'};
        }
      observe_mode (m);
    }
  else
    {
      CAT_ERROR ("unexpected response" << reply);
      throw error {tr ("DX Lab Suite Commander didn't respond correctly polling mode: ") + reply};
    }
  return m;
}

void DXLabSuiteCommanderTransceiver::simple_command (QString const& cmd)
{
  if (!commander_) return;

  CAT_TRACE (cmd);

  if (!write_to_port (cmd))
    {
      CAT_ERROR ("failed:" << commander_->errorString ());
      throw error {tr ("DX Lab Suite Commander send command failed\n") + commander_->errorString ()};
    }
}

QString DXLabSuiteCommanderTransceiver::command_with_reply (QString const& cmd)
{
  if (!commander_) return QString {};

  if (!write_to_port (cmd))
    {
      CAT_ERROR ("failed to send command:" << commander_->errorString ());
      throw error {
        tr ("DX Lab Suite Commander send command failed \"%1\": %2\n")
          .arg (cmd)
          .arg (commander_->errorString ())
          };
    }

  // waitForReadReady appears to be unreliable on Windows timing out
  // when data is waiting so retry a few times
  unsigned retries {5};
  bool replied {false};
  while (!replied && --retries)
    {
      replied = commander_->waitForReadyRead ();
      if (!replied && commander_->error () != commander_->SocketTimeoutError)
        {
          CAT_ERROR (cmd << "failed to read reply:" << commander_->errorString ());
          throw error {
            tr ("DX Lab Suite Commander send command \"%1\" read reply failed: %2\n")
              .arg (cmd)
              .arg (commander_->errorString ())
              };
        }
    }

  if (!replied)
    {
      CAT_ERROR (cmd << "retries exhausted");
      throw error {
        tr ("DX Lab Suite Commander retries exhausted sending command \"%1\"")
          .arg (cmd)
          };
    }

  QString result = commander_->readAll ();

  if (result != NULL)
  {
  CAT_TRACE (cmd << " -> " << QString {result});
  static QRegularExpression const readback {QStringLiteral (
    "^<Cmd(?:Freq|TXFreq|Split|Mode|Tx):[0-9]{1,3}>[A-Za-z0-9 +.,-]{1,32}$")};
  if (readback.match (result).hasMatch ())
    RigDiagnosticReport::record (QStringLiteral ("CAT ← ") + result);
  return result;                // converting raw UTF-8 bytes to QString
  }
  return "";
}

bool DXLabSuiteCommanderTransceiver::write_to_port (QString const& s)
{
  RigDiagnosticReport::record (QStringLiteral ("WSJT-X CAT → ") + s);
  auto data = s.toLocal8Bit ();
  auto to_send = data.constData ();
  auto length = data.size ();

  qint64 total_bytes_sent {0};
  while (total_bytes_sent < length)
    {
      auto bytes_sent = commander_->write (to_send + total_bytes_sent, length - total_bytes_sent);
      if (bytes_sent < 0 || !commander_->waitForBytesWritten ())
        {
          RigDiagnosticReport::record (QStringLiteral ("CAT command write failed"));
          return false;
        }

      total_bytes_sent += bytes_sent;
    }
  return true;
}

QString DXLabSuiteCommanderTransceiver::frequency_to_string (Frequency f) const
{
  // number is localized and in kHz, avoid floating point translation
  // errors by adding a small number (0.1Hz)
  return QString {"%L1"}.arg (f / 1e3 + 1e-4, 10, 'f', 3);
}

auto DXLabSuiteCommanderTransceiver::string_to_frequency (QString s) const -> Frequency
{
  // temporary hack because Commander is returning invalid UTF-8 bytes
  s.replace (QChar {QChar::ReplacementCharacter}, locale_.groupSeparator ());

  // remove DP - relies on n.nnn kHz format so we can do ulonglong
  // conversion to Hz
  bool ok;

  // auto f = locale_.toDouble (s, &ok); // use when CmdSendFreq and
                                      // CmdSendTxFreq reinstated

  auto f = QLocale::c ().toDouble (s, &ok); // temporary fix

  if (!ok)
    {
      throw error {tr ("DX Lab Suite Commander sent an unrecognized frequency")};
    }
  return (f + 1e-4) * 1e3;
}
