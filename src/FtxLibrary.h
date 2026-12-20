#pragma once

// The FT8 / FT4 decoder and encoder library (WSJT-X's Fortran code, built from
// engine/wsjtx by build-ftx.sh): ftx.dll on Windows, libftx.so on Linux,
// libftx.dylib on macOS. Loaded at run time, so the app itself is built with
// any C++ compiler (MSVC included) and needs no Fortran.
//
// The library keeps state between calls (WSJT-X's decoders remember earlier
// passes, hashed call signs, saved waveform tables ...), so each copy is used
// from one thread only: instance() (ftx) decodes in FtWorker's thread, and
// txInstance() (ftx_tx, the same code built under a second name) makes the
// transmit messages and audio in the GUI thread.

#include <QString>
#include <atomic>
#include <cstdint>

class FtxLibrary
{
public:
    using DecodeCb = void (*)(void *user, int snr, float dt, float freq, const char *msg37, int nap, float qual);

    static FtxLibrary &instance(); // decoding
    static FtxLibrary &txInstance(); // encoding / transmit audio

    // Loads the library once (later calls return the first result).
    bool load();
    bool loaded() const
    {
        return m_loaded;
    }
    QString error() const
    {
        return m_error;
    }
    QString path() const
    {
        return m_path;
    }
    // Where a library file (base name "ftx" or "ftx_tx") is looked for, in order.
    static QStringList candidates(const QString &base);
    static QString fileName(const QString &base);

    // ftx_ft8_decode(iwave[180000], nutc, nzhsym, nfa, nfb, nfqso, nftx, ndepth,
    //                nqsoprogress, lapon, lapcqonly, ncontest, mycall, hiscall, hisgrid, cb, user)
    void (*ft8Decode)(const std::int16_t *,
                      int,
                      int,
                      int,
                      int,
                      int,
                      int,
                      int,
                      int,
                      int,
                      int,
                      int,
                      const char *,
                      const char *,
                      const char *,
                      DecodeCb,
                      void *)
        = nullptr;
    // ftx_ft4_decode(iwave[72576], nfa, nfb, nfqso, ndepth, nqsoprogress, lapcqonly, ncontest,
    //                mycall, hiscall, cb, user)
    void (*ft4Decode)(
        const std::int16_t *, int, int, int, int, int, int, int, const char *, const char *, DecodeCb, void *)
        = nullptr;
    // ftx_encode(mode 8|4, msg, msgsent[38], itone[]) -> number of tones (0: cannot be sent)
    int (*encode)(int, const char *, char *, int *) = nullptr;
    // ftx_wave(mode, itone, fs, f0, wave, maxn) -> samples written
    int (*wave)(int, const int *, float, float, float *, int) = nullptr;
    // ftx_set_calls(mycall, hiscall): for hashed (compound) calls
    void (*setCalls)(const char *, const char *) = nullptr;
    // ftx_set_live(1): WSJT-X's time limits for the early FT8 passes (optional: older libraries lack it)
    void (*setLive)(int) = nullptr;

private:
    explicit FtxLibrary(const QString &base)
        : m_base(base)
    {
    }
    bool loadFile(const QString &path);
    QString m_base;
    bool m_tried = false;
    std::atomic<bool> m_loaded {false};
    QString m_error;
    QString m_path;
};
