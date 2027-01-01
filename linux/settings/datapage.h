#pragma once

#include <QLabel>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

namespace aster {

// What aster-download-model fetches: whether it is there, how large it is,
// whether there is a newer one, and buttons to fetch it.
class DataPage : public QWidget {
public:
    // `directory`: where the data goes. `changed` is called when something new
    // is in its place.
    DataPage(const QString &directory, std::function<void()> changed, QWidget *parent = nullptr);
    ~DataPage() override;

    void load(); // what is there by now
    bool busy() const { return process_.state() != QProcess::NotRunning; }

private:
    struct Part {
        QString name;    // as aster-download-model calls it
        QString version; // what would be fetched ("": not known)
        QString file;
        QString title;
        bool optional = false;
        bool terms = false;
        bool wanted = false; // it is missing (and not optional), or there is a newer one
        QLabel *status = nullptr;
        QPushButton *fetch = nullptr;
    };

    void askVersions();
    bool agrees(const QStringList &names);
    void fetch(QStringList names);
    void fetchNext();
    void tellFetching(bool again);
    void read();
    void finished(bool ok);
    void stop();

    const QString directory_;
    const std::function<void()> changed_;
    QString program_;
    std::vector<Part> parts_;
    QStringList queue_; // still to fetch, the one being fetched first
    int total_ = 0;
    bool stopped_ = false;
    QByteArray output_;
    QProcess process_;
    QPushButton *fetchAll_, *stop_;
    QProgressBar *progress_;
    QLabel *message_;
};

} // namespace aster
