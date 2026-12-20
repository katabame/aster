#include "common.h"

#include "utf8.h"

#include <QDBusConnection>
#include <QDBusMessage>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace aster {

namespace fs = std::filesystem;

std::string trimmed(const QString &text) {
    QString one = text;
    return one.replace(QLatin1Char('\t'), QLatin1Char(' ')).trimmed().toStdString();
}

std::optional<std::string> readFile(const std::string &path) {
    std::error_code ec;
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return fs::exists(pathFromUtf8(path), ec) || ec ? std::nullopt
                                                        : std::optional<std::string>("");
    }
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool writeFile(const std::string &path, const std::string &text) {
    const fs::path target = linkTarget(pathFromUtf8(path));
    fs::path tmp = target;
    tmp += ".new";
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (!out) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    const auto kept = fs::status(target, ec); // (it may be private)
    if (!ec && fs::exists(kept)) {
        fs::permissions(tmp, kept.permissions(), ec);
    }
    return replaceFile(tmp, target);
}

void reloadFcitx() {
    auto call = QDBusMessage::createMethodCall(
        QStringLiteral("org.fcitx.Fcitx5"), QStringLiteral("/controller"),
        QStringLiteral("org.fcitx.Fcitx.Controller1"), QStringLiteral("ReloadAddonConfig"));
    call << QStringLiteral("aster");
    call.setAutoStartService(false);
    QDBusConnection::sessionBus().send(call);
}

QLabel *note(const QString &text) {
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    return label;
}

QPushButton *button(const char *name, const QString &text) {
    auto *made = new QPushButton(text);
    made->setObjectName(QString::fromLatin1(name));
    return made;
}

} // namespace aster
