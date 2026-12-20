#include "AsyncAppend.h"

#include <QFile>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace
{
class Writer
{
public:
    Writer()
        : m_thread([this]() { run(); })
    {
    }
    ~Writer()
    {
        {
            std::lock_guard<std::mutex> l(m_mutex);
            m_quit = true;
        }
        m_cv.notify_all();
        m_thread.join();
    }
    void add(const QString &path, const QByteArray &data)
    {
        {
            std::lock_guard<std::mutex> l(m_mutex);
            m_queue.emplace_back(path, data);
        }
        m_cv.notify_all();
    }
    void flush()
    {
        std::unique_lock<std::mutex> l(m_mutex);
        m_done.wait(l, [this]() { return m_queue.empty() && !m_busy; });
    }

private:
    void run()
    {
        std::unique_lock<std::mutex> l(m_mutex);
        while (true)
        {
            m_cv.wait(l, [this]() { return m_quit || !m_queue.empty(); });
            if (m_queue.empty() && m_quit)
                return;
            // Take everything queued; write each file's lines with one open.
            std::deque<std::pair<QString, QByteArray>> work;
            work.swap(m_queue);
            m_busy = true;
            l.unlock();
            while (!work.empty())
            {
                const QString path = work.front().first;
                QByteArray data;
                for (auto it = work.begin(); it != work.end();)
                {
                    if (it->first == path)
                    {
                        data += it->second;
                        it = work.erase(it);
                    }
                    else
                        ++it;
                }
                QFile f(path);
                if (f.open(QIODevice::WriteOnly | QIODevice::Append))
                    f.write(data);
            }
            l.lock();
            m_busy = false;
            m_done.notify_all();
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_cv, m_done;
    std::deque<std::pair<QString, QByteArray>> m_queue;
    bool m_quit = false, m_busy = false;
    std::thread m_thread;
};

Writer &writer()
{
    static Writer w;
    return w;
}
} // namespace

void AsyncAppend::append(const QString &path, const QByteArray &data)
{
    if (!path.isEmpty() && !data.isEmpty())
        writer().add(path, data);
}

void AsyncAppend::flush()
{
    writer().flush();
}
