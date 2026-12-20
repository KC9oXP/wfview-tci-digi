#include "FtxLibrary.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QStandardPaths>
#include <QStringList>

FtxLibrary &FtxLibrary::instance()
{
    static FtxLibrary lib(QStringLiteral("ftx"));
    return lib;
}

FtxLibrary &FtxLibrary::txInstance()
{
    static FtxLibrary lib(QStringLiteral("ftx_tx"));
    return lib;
}

QString FtxLibrary::fileName(const QString &base)
{
#if defined(Q_OS_WIN)
    return base + QStringLiteral(".dll");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("lib") + base + QStringLiteral(".dylib");
#else
    return QStringLiteral("lib") + base + QStringLiteral(".so");
#endif
}

QStringList FtxLibrary::candidates(const QString &base)
{
    const QString app = QCoreApplication::applicationDirPath();
    const QString file = fileName(base);
    QStringList out;
    out << QDir(app).filePath(file) // next to the program (Windows zip, a build folder)
        << QDir(app).filePath(QStringLiteral("../lib/") + file) // AppImage usr/lib
        << QDir(app).filePath(QStringLiteral("../Frameworks/") + file) // macOS bundle
        << QDir(app).filePath(QStringLiteral("ftx/build/") + file); // built in place
    return out;
}

bool FtxLibrary::load()
{
    if (m_tried)
        return m_loaded;
    m_tried = true;
    const bool tx = m_base != QLatin1String("ftx");
    if (tx && !instance().load())
    {
        m_error = instance().error();
        return false;
    }
    QStringList tried;
    for (const QString &p : candidates(m_base))
    {
        if (QFileInfo::exists(p))
            return loadFile(p);
        tried << p;
    }
    if (tx)
    {
        // An older build folder with only ftx: a private copy under the second name.
        const QString copy = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                 .filePath(QStringLiteral("wfview-tci-digi-%1-%2")
                                               .arg(QCoreApplication::applicationPid())
                                               .arg(fileName(m_base)));
        QFile::remove(copy);
        if (QFile::copy(instance().path(), copy))
            return loadFile(copy);
        tried << copy;
    }
    m_error = QCoreApplication::translate("FtxLibrary", "The FT8/FT4 decoder library was not found. Looked for:\n%1")
                  .arg(tried.join(QLatin1Char('\n')));
    return false;
}

bool FtxLibrary::loadFile(const QString &p)
{
    auto *lib = new QLibrary(QFileInfo(p).absoluteFilePath());
    if (!lib->load())
    {
        m_error = QCoreApplication::translate("FtxLibrary", "%1 could not be loaded: %2").arg(p, lib->errorString());
        delete lib;
        return false;
    }
    ft8Decode = reinterpret_cast<decltype(ft8Decode)>(lib->resolve("ftx_ft8_decode"));
    ft4Decode = reinterpret_cast<decltype(ft4Decode)>(lib->resolve("ftx_ft4_decode"));
    encode = reinterpret_cast<decltype(encode)>(lib->resolve("ftx_encode"));
    wave = reinterpret_cast<decltype(wave)>(lib->resolve("ftx_wave"));
    setCalls = reinterpret_cast<decltype(setCalls)>(lib->resolve("ftx_set_calls"));
    setLive = reinterpret_cast<decltype(setLive)>(lib->resolve("ftx_set_live"));
    if (!ft8Decode || !ft4Decode || !encode || !wave || !setCalls)
    {
        m_error = QCoreApplication::translate("FtxLibrary", "%1 is not the FT8/FT4 library of this version.").arg(p);
        ft8Decode = nullptr;
        ft4Decode = nullptr;
        encode = nullptr;
        wave = nullptr;
        setCalls = nullptr;
        setLive = nullptr;
        lib->unload();
        delete lib;
        return false;
    }
    m_path = QFileInfo(p).absoluteFilePath();
    m_loaded = true; // kept loaded for the life of the program
    return true;
}
