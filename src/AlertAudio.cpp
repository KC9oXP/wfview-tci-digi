#include "AlertAudio.h"

#include <QElapsedTimer>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QThread>

#ifdef Q_OS_WIN
// clang-format off
#include <windows.h>
#include <mmsystem.h>
// clang-format on
#endif

#ifdef Q_OS_WIN
namespace
{
QString deviceName(UINT id)
{
    WAVEOUTCAPSW caps;
    if (waveOutGetDevCapsW(id, &caps, sizeof(caps)) != MMSYSERR_NOERROR)
        return QString();
    return QString::fromWCharArray(caps.szPname).trimmed(); // Windows cuts it at 31 characters
}
} // namespace

QStringList AlertAudio::devices()
{
    QStringList out;
    const UINT n = waveOutGetNumDevs();
    for (UINT i = 0; i < n; ++i)
    {
        const QString name = deviceName(i);
        if (!name.isEmpty() && !out.contains(name))
            out << name;
    }
    return out;
}

void AlertAudioWorker::play(const QByteArray &pcm, int sampleRate, const QString &device)
{
    UINT id = WAVE_MAPPER;
    QString note;
    if (!device.isEmpty())
    {
        const UINT n = waveOutGetNumDevs();
        for (UINT i = 0; i < n && id == WAVE_MAPPER; ++i)
            if (deviceName(i) == device)
                id = i;
        if (id == WAVE_MAPPER)
            note = tr("\"%1\" is not there; played on the default sound device").arg(device);
    }
    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 1;
    f.nSamplesPerSec = DWORD(sampleRate);
    f.wBitsPerSample = 16;
    f.nBlockAlign = 2;
    f.nAvgBytesPerSec = DWORD(sampleRate) * 2;
    HWAVEOUT out = nullptr;
    const MMRESULT r = waveOutOpen(&out, id, &f, 0, 0, CALLBACK_NULL);
    if (r != MMSYSERR_NOERROR)
    {
        emit finished(tr("the sound device could not be opened (error %1)").arg(r));
        return;
    }
    QByteArray data = pcm; // waveOut wants it writable and in place until done
    WAVEHDR h = {};
    h.lpData = data.data();
    h.dwBufferLength = DWORD(data.size());
    MMRESULT w = waveOutPrepareHeader(out, &h, sizeof(h));
    if (w == MMSYSERR_NOERROR)
        w = waveOutWrite(out, &h, sizeof(h));
    if (w == MMSYSERR_NOERROR)
    {
        // A device that was unplugged may never report the end.
        const qint64 limit = pcm.size() / 2 * 1000LL / sampleRate + 3000;
        QElapsedTimer t;
        t.start();
        while (!(h.dwFlags & WHDR_DONE) && !stop && t.elapsed() < limit)
            QThread::msleep(20);
    }
    waveOutReset(out);
    waveOutUnprepareHeader(out, &h, sizeof(h));
    waveOutClose(out);
    emit finished(w == MMSYSERR_NOERROR ? note : tr("the sound device did not take the sound (error %1)").arg(w));
}

#else

QStringList AlertAudio::devices()
{
    QStringList out;
#ifndef Q_OS_MACOS
    const QString pactl = QStandardPaths::findExecutable(QStringLiteral("pactl"));
    if (!pactl.isEmpty())
    {
        QProcess p;
        p.start(pactl, {QStringLiteral("list"), QStringLiteral("short"), QStringLiteral("sinks")});
        if (p.waitForFinished(1500))
            for (const QString &line : QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n')))
            {
                const QString name = line.section(QLatin1Char('\t'), 1, 1);
                if (!name.isEmpty())
                    out << name;
            }
    }
#endif
    return out;
}

void AlertAudioWorker::play(const QByteArray &pcm, int sampleRate, const QString &device)
{
    QString exe;
    QStringList args;
    QTemporaryFile file;
    const auto find = [](const char *name) { return QStandardPaths::findExecutable(QLatin1String(name)); };
#ifdef Q_OS_MACOS
    // afplay wants a file.
    exe = find("afplay");
    file.setFileTemplate(QStringLiteral("/tmp/tci-digi-alert-XXXXXX.wav"));
    if (file.open())
    {
        const auto le = [](quint32 v, int n)
        {
            QByteArray b;
            for (int i = 0; i < n; ++i)
                b += char(v >> (8 * i) & 0xff);
            return b;
        };
        const quint32 n = quint32(pcm.size()), rate = quint32(sampleRate);
        file.write("RIFF" + le(36 + n, 4) + "WAVEfmt " + le(16, 4) + le(1, 2) + le(1, 2) + le(rate, 4)
                   + le(rate * 2, 4) + le(2, 2) + le(16, 2) + "data" + le(n, 4) + pcm);
        file.flush();
    }
    args << file.fileName();
#else
    exe = find("paplay");
    if (!exe.isEmpty())
    {
        args << QStringLiteral("--raw") << QStringLiteral("--format=s16le") << QStringLiteral("--channels=1")
             << QStringLiteral("--rate=%1").arg(sampleRate);
        if (!device.isEmpty())
            args << QStringLiteral("--device=") + device;
    }
    else
    {
        exe = find("aplay");
        args << QStringLiteral("-q") << QStringLiteral("-t") << QStringLiteral("raw") << QStringLiteral("-f")
             << QStringLiteral("S16_LE") << QStringLiteral("-c") << QStringLiteral("1") << QStringLiteral("-r")
             << QString::number(sampleRate) << QStringLiteral("-");
    }
#endif
    if (exe.isEmpty())
    {
        emit finished(tr("no sound player found (install paplay or aplay)"));
        return;
    }
    QProcess p;
    p.start(exe, args);
    if (!p.waitForStarted(3000))
    {
        emit finished(p.errorString());
        return;
    }
#ifndef Q_OS_MACOS
    p.write(pcm);
    p.closeWriteChannel();
#endif
    const qint64 limit = pcm.size() / 2 * 1000LL / sampleRate + 5000;
    QElapsedTimer t;
    t.start();
    while (!p.waitForFinished(50) && p.state() != QProcess::NotRunning)
        if (stop || t.elapsed() > limit)
        {
            p.kill();
            p.waitForFinished(1000);
            emit finished(QString());
            return;
        }
    const QString err = QString::fromUtf8(p.readAllStandardError()).trimmed().section(QLatin1Char('\n'), 0, 0);
    emit finished(p.exitCode() == 0 ? QString() : (err.isEmpty() ? tr("the sound could not be played") : err));
}
#endif

AlertAudio::AlertAudio(QObject *parent)
    : QObject(parent)
{
    m_thread = new QThread(this);
    m_thread->setObjectName(QStringLiteral("soundAlerts"));
    m_worker = new AlertAudioWorker();
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(this, &AlertAudio::request, m_worker, &AlertAudioWorker::play);
    connect(m_worker,
            &AlertAudioWorker::finished,
            this,
            [this](const QString &error)
            {
                m_busy = false;
                emit finished(error);
            });
}

AlertAudio::~AlertAudio()
{
    m_worker->stop = true;
    if (m_thread->isRunning())
    {
        m_thread->quit();
        m_thread->wait(6000);
    }
    else
        delete m_worker;
}

void AlertAudio::play(const QByteArray &pcm, int sampleRate, const QString &device)
{
    if (!m_thread->isRunning())
        m_thread->start(); // only once a sound is really wanted
    m_worker->stop = false;
    m_busy = true;
    emit request(pcm, sampleRate, device);
}

void AlertAudio::stop()
{
    m_worker->stop = true;
}
