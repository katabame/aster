#include "window.h"

#include "chord.h"
#include "common.h"
#include "conf.h"
#include "datapage.h"
#include "diagnosispage.h"
#include "dictionary.h"
#include "discord.h"
#include "fields.h"
#include "gpustate.h"
#include "kanachords.h"
#include "keyspage.h"
#include "languagemodel.h"
#include "lattice.h"
#include "notationdialog.h"
#include "passphrasedialog.h"
#include "chorddialog.h"
#include "autobackup.h"
#include "contactsdialog.h"
#include "documents.h"
#include "guidedialog.h"
#include "trialwidget.h"
#include "timingdialog.h"
#include "romajidialog.h"
#include "settingsearch.h"
#include "synckey.h"
#include "textwordsdialog.h"
#include "updatespage.h"
#include "usagepage.h"
#include "utf8.h"

#include <QAbstractItemView>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QScrollArea>
#include <QStringDecoder>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <tuple>
#include <utility>

#include <iconv.h>

namespace aster {

namespace fs = std::filesystem;

// WordDialog ----------------------------------------------------------------

WordDialog::WordDialog(const UserWord &word, bool add, QWidget *parent)
    : QDialog(parent), word_(word), reading_(new QLineEdit(qs(word.reading))),
      text_(new QLineEdit(qs(word.text))), comment_(new QLineEdit(qs(word.comment))),
      pos_(new QComboBox) {
    setWindowTitle(add ? QStringLiteral("単語の追加") : QStringLiteral("単語の編集"));
    reading_->setObjectName(QStringLiteral("reading"));
    text_->setObjectName(QStringLiteral("text"));
    comment_->setObjectName(QStringLiteral("comment"));
    pos_->setObjectName(QStringLiteral("pos"));
    for (const auto &name : userWordPos()) {
        pos_->addItem(qs(name));
    }
    const QString pos = word.pos.empty() ? QStringLiteral("名詞") : qs(word.pos);
    if (pos_->findText(pos) < 0) {
        pos_->addItem(pos);
    }
    pos_->setCurrentText(pos);

    auto *form = new QFormLayout(this);
    form->addRow(QStringLiteral("読み(&R)"), reading_);
    form->addRow(QStringLiteral("語(&W)"), text_);
    form->addRow(QStringLiteral("品詞(&P)"), pos_);
    form->addRow(QStringLiteral("コメント(&C)"), comment_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, this, &WordDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(buttons);
    resize(420, sizeHint().height());
}

void WordDialog::accept() {
    const std::string reading = normalizeUserReading(trimmed(reading_->text()));
    // (Spaces around the word are a part of it.)
    QString typed = text_->text();
    const std::string text = isBlankText(typed.toStdString())
                                 ? std::string()
                                 : typed.replace(QLatin1Char('\t'), QLatin1Char(' ')).toStdString();
    if (reading.empty() || text.empty() || reading[0] == '!' || reading[0] == '#') {
        QMessageBox::information(this, kTitle, QStringLiteral("読みと語を入力してください。"));
        return;
    }
    word_ = {reading, text, pos_->currentText().toStdString(), trimmed(comment_->text())};
    QDialog::accept();
}

bool changeWord(QWidget *parent, const std::string &path, const UserWord &old,
                const UserWord &now) {
    UserDictionary dictionary;
    const auto bytes = readFile(path);
    if (!bytes || !dictionary.assign(*bytes)) {
        QMessageBox::critical(parent, kTitle,
                              QStringLiteral("辞書のファイルを読み込めません。\n") + qs(path));
        return false;
    }
    const bool renamed = now.reading != old.reading || now.text != old.text;
    if (renamed && dictionary.contains(now.reading, now.text)) {
        QMessageBox::information(parent, kTitle,
                                 QStringLiteral("同じ読みと語がもう登録されています。"));
        return false;
    }
    if (dictionary.contains(old.reading, old.text) ? !replaceUserWord(path, old, now)
                                                   : addUserWords(path, {now}) < 0) {
        QMessageBox::critical(parent, kTitle,
                              QStringLiteral("辞書を保存できません。\n") + qs(path));
        return false;
    }
    return true;
}

// Table -----------------------------------------------------------------------

class Table::Model : public QAbstractTableModel {
public:
    Model(const QStringList &headers, QObject *parent)
        : QAbstractTableModel(parent), headers_(headers) {}
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(rows_.size());
    }
    int columnCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(headers_.size());
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
            return {};
        }
        return rows_[static_cast<size_t>(index.row())].value(index.column());
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        return role == Qt::DisplayRole && orientation == Qt::Horizontal
                   ? QVariant(headers_.value(section))
                   : QVariant();
    }
    void fill(std::vector<QStringList> rows) {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    }

private:
    QStringList headers_;
    std::vector<QStringList> rows_;
};

Table::Table(const QStringList &headers, const char *name, QWidget *parent)
    : search(new QLineEdit), view(new QTableView), model_(new Model(headers, parent)),
      shown_(new QSortFilterProxyModel(parent)) {
    view->setObjectName(QString::fromLatin1(name));
    search->setObjectName(QString::fromLatin1(name) + QStringLiteral("Search"));
    search->setPlaceholderText(QStringLiteral("検索"));
    search->setClearButtonEnabled(true);
    shown_->setSourceModel(model_);
    shown_->setFilterKeyColumn(-1);
    QObject::connect(search, &QLineEdit::textChanged, shown_,
                     &QSortFilterProxyModel::setFilterFixedString);
    view->setModel(shown_);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setAlternatingRowColors(true);
    view->verticalHeader()->hide();
    view->horizontalHeader()->setStretchLastSection(true);
    view->setColumnWidth(0, 180);
    view->setColumnWidth(1, 200);
}

void Table::fill(std::vector<QStringList> rows) { model_->fill(std::move(rows)); }

std::vector<size_t> Table::selected() const {
    std::vector<size_t> rows;
    for (const auto &index : view->selectionModel()->selectedRows()) {
        rows.push_back(static_cast<size_t>(shown_->mapToSource(index).row()));
    }
    return rows;
}

void Table::select(size_t row) {
    const auto index = shown_->mapFromSource(model_->index(static_cast<int>(row), 0));
    if (index.isValid()) {
        view->selectRow(index.row());
        view->scrollTo(index);
    }
}

// SettingsWindow --------------------------------------------------------------

namespace {

// A page that may be higher than the window.
QWidget *scrolled(QWidget *widget) {
    auto *inner = new QWidget;
    auto *layout = new QVBoxLayout(inner);
    layout->addWidget(widget);
    layout->addStretch(1);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(inner);
    return scroll;
}

// `large`, which gets the room, with settings below it (or, if `first`, above).
QWidget *above(QWidget *large, QWidget *settings, bool first = false) {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(9, 9, 9, 9);
    layout->setSpacing(12);
    large->layout()->setContentsMargins(0, 0, 0, 0);
    if (first) {
        layout->addWidget(settings);
    }
    layout->addWidget(large, 1);
    if (!first) {
        layout->addWidget(settings);
    }
    return page;
}

// A path of the settings: ~/ is the home directory, as the input method has it.
std::string inHome(const std::string &path) {
    return path.starts_with("~/") ? QDir::homePath().toStdString() + path.substr(1) : path;
}

// The files that aster-cli converts with, where the settings name others.
QStringList chosenFiles(const std::function<std::string(const std::string &key)> &value) {
    QStringList arguments;
    for (const auto &[key, option] : {std::pair("ModelPath", "-m"), std::pair("DictionaryPath", "-d")}) {
        if (const std::string path = value(key); !path.empty()) {
            arguments << QString::fromLatin1(option) << qs(inHome(path));
        }
    }
    return arguments;
}

// A file named in the settings, as the input method finds it.
std::string namedPath(const std::string &name) {
    return name.find('/') != std::string::npos
               ? inHome(name)
               : QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                        QStringLiteral("aster/") + qs(name))
                     .toStdString();
}

} // namespace

SettingsWindow::SettingsWindow(backup::Paths paths, const DataFiles &files, update::Source source)
    : openText([](const std::string &path) {
          return QDesktopServices::openUrl(QUrl::fromLocalFile(qs(path)));
      }),
      chooseWords([this] {
          return QFileDialog::getOpenFileName(
              this, QStringLiteral("取り込むファイル（ほかの日本語入力の書き出しか、連絡先の .vcf）"), QDir::homePath(),
              QStringLiteral("単語と連絡先 (*.txt *.tsv *.db *.vcf);;すべてのファイル (*)"));
      }),
      chooseTexts([this] {
          return QFileDialog::getOpenFileNames(
              this, QStringLiteral("自分で書いた文章を選ぶ"), QDir::homePath(),
              QStringLiteral("文書 (*.txt *.md *.org *.tex *.docx *.odt *.epub *.pdf *.html *.csv *.tsv);;"
                             "すべてのファイル (*)"));
      }),
      chooseFolder([this](const QString &last) {
          return QFileDialog::getExistingDirectory(this, QStringLiteral("自分で書いた文書のあるフォルダーを選ぶ"),
                                                   last.isEmpty() ? QDir::homePath() : last);
      }),
      chooseLayoutFile([this] {
          return QFileDialog::getOpenFileName(
              this, QStringLiteral("かな配列の定義ファイルを選ぶ"), QDir::homePath(),
              QStringLiteral("かな配列 (*.yab *.bnz *.txt);;すべてのファイル (*)"));
      }),
      chooseBackup([this](const QString &name) {
          return name.isEmpty()
                     ? QFileDialog::getOpenFileName(this, QStringLiteral("戻すバックアップ"),
                                                    QDir::homePath())
                     : QFileDialog::getSaveFileName(this, QStringLiteral("バックアップの保存先"),
                                                    QDir::homePath() + QLatin1Char('/') + name);
      }),
      paths_(std::move(paths)), notationFile_(files.notation), azikFile_(files.azik),
      chordsFile_(files.chords), search_(new QLineEdit), list_(new QListWidget),
      pages_(new QStackedWidget), found_(new QTableWidget(0, 2)) {
    using P = SettingsPage;
    setWindowTitle(kTitle);
    search_->setObjectName(QStringLiteral("settingsSearch"));
    search_->setPlaceholderText(QStringLiteral("設定を検索"));
    search_->setClearButtonEnabled(true);
    list_->setObjectName(QStringLiteral("pageList"));
    list_->setAccessibleName(QStringLiteral("ページ"));
    list_->setSpacing(1);
    pages_->setObjectName(QStringLiteral("pages"));

    addPage(P::Input, scrolled(fieldsOf(P::Input, {{"KanaLayout", layoutRow()},
                                                    {"RomajiTable", romajiRow()},
                                                    {"ChordTable", chordRow()}})));
    chordFit_ = button("chordFit", QStringLiteral("指に合わせる(&F)..."));
    connect(chordFit_, &QPushButton::clicked, this, [this] { fitChords(); });
    chordFit_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    fields_[P::Input]->addBelow("ChordTiming", chordFit_);
    addPage(P::Conversion, scrolled(fieldsOf(P::Conversion)));
    addPage(P::Model, scrolled(fieldsOf(P::Model)));
    addPage(P::Candidates, scrolled(fieldsOf(P::Candidates)));
    addPage(P::Style, scrolled(fieldsOf(P::Style)));
    addPage(P::Notation, notationPage());
    keys_ = new KeysPage(paths_.settings);
    addPage(P::Keys, keys_);
    addPage(P::Words, above(wordsPage(), fieldsOf(P::Words)));
    addPage(P::Blocked, blockedPage());
    addPage(P::Learning, above(learnedPage(), fieldsOf(P::Learning), true));
    fields_[P::Learning]->addBelow("SyncFolder", encryptionRow());
    fields_[P::Learning]->saved = [this](const std::string &key) {
        if (key == "SyncFolder") {
            loadEncryption();
        }
    };
    addPage(P::Assistant, assistantPage());
    addPage(P::Apps, appsPage());
    usage_ = new UsagePage((pathFromUtf8(paths_.history).parent_path() / "usage.tsv").string());
    addPage(P::Usage, above(usage_, fieldsOf(P::Usage), true));
    const QString data = qs(pathFromUtf8(paths_.userDictionary).parent_path().string());
    data_ = new DataPage(data, [] { reloadFcitx(); });
    addPage(P::Data, data_);
    updates_ = new UpdatesPage(std::move(source), updateWay(discord::currentSystem().image));
    addPage(P::Updates, above(updates_, fieldsOf(P::Updates), true));
    diagnosis_ = new DiagnosisPage(installed(data.toStdString()), [this] {
        auto findings = diagnoseFcitx(
            pathFromUtf8(paths_.settings).parent_path().parent_path().string(), fcitxAddonFolders(),
            fcitxRuns());
        for (auto &finding : diagnoseGnome()) {
            findings.push_back(std::move(finding));
        }
        return findings;
    });
    addPage(P::Diagnosis, diagnosis_);
    addPage(P::Other, otherPage());
    // (Who does not want Aster to look for them is not to be surprised, either.)
    connect(pages_, &QStackedWidget::currentChanged, this, [this](int row) {
        if (row == rows_[P::Diagnosis]) {
            diagnosis_->load();
        }
        if (row == rows_[P::Updates]) {
            updates_->open(confValue(readFile(paths_.settings).value_or(""), "CheckForUpdates") != "False");
        }
    });

    // What became of the GPU, as long as it is wanted. (It takes a moment.)
    fields_[P::Model]->tell("UseGpu", [data] {
        const GpuState state = readGpuState((data + QStringLiteral("/gpu-state.txt")).toStdString());
        return state.kind == GpuState::Kind::None ? QString() : qs(gpuStateText(state));
    });
    fields_[P::Conversion]->tell("EnableNames", [this, data] {
        const bool there = QFile::exists(data + QStringLiteral("/names.tsv")) ||
                           !namedPath("names.tsv").empty();
        return there || confValue(readFile(paths_.settings).value_or(""), "EnableNames") == "False"
                   ? QString()
                   : QStringLiteral("名前のデータがまだありません。「データ」のページで「固有名詞」を取得してください。");
    });
    fields_[P::Model]->tell("UseLanguageModel", [this, data] {
        const QString file = QString::fromLatin1(kLanguageModelFile);
        const bool there = QFile::exists(data + QLatin1Char('/') + file) || !namedPath(kLanguageModelFile).empty();
        return there || confValue(readFile(paths_.settings).value_or(""), "UseLanguageModel") != "True"
                   ? QString()
                   : QStringLiteral("モデルがまだありません。「データ」のページで「言語モデル」を取得してください。");
    });
    auto *looking = new QTimer(this);
    connect(looking, &QTimer::timeout, this, [this] {
        for (const P page : {P::Conversion, P::Model}) {
            if (isActiveWindow() && pages_->currentIndex() == rows_[page]) {
                fields_[page]->load();
            }
        }
    });
    looking->start(1000);

    found_->setObjectName(QStringLiteral("found"));
    found_->setHorizontalHeaderLabels({QStringLiteral("設定"), QStringLiteral("ページ")});
    found_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    found_->setSelectionBehavior(QAbstractItemView::SelectRows);
    found_->setSelectionMode(QAbstractItemView::SingleSelection);
    found_->verticalHeader()->hide();
    found_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    found_->setColumnWidth(1, 170);
    pages_->addWidget(found_);
    auto go = [this](int row) {
        if (row >= 0 && static_cast<size_t>(row) < foundPlaces_.size()) {
            goTo(Place(foundPlaces_[static_cast<size_t>(row)]));
        }
    };
    connect(found_, &QTableWidget::cellClicked, this, go);
    connect(found_, &QTableWidget::cellActivated, this, go);
    connect(search_, &QLineEdit::textChanged, this, [this] { search(); });
    connect(search_, &QLineEdit::returnPressed, this, [go] { go(0); });
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0) {
            search_->clear();
            pages_->setCurrentIndex(row);
        }
    });

    auto *left = new QVBoxLayout;
    left->addWidget(search_);
    left->addWidget(list_, 1);
    guide_ = button("guide", QStringLiteral("はじめに(&G)..."));
    guide_->setToolTip(QStringLiteral("よく使う設定を、試しながら順に選びます"));
    connect(guide_, &QPushButton::clicked, this, [this] { openGuide(); });
    left->addWidget(guide_);
    auto *all = new QWidget;
    auto *layout = new QHBoxLayout(all);
    layout->addLayout(left);
    auto *right = new QVBoxLayout;
    right->addWidget(pages_, 1);
    trial_ = makeTrial([this](const std::string &key) { return settingNow(key); }, all);
    trial_->setToolTip(QStringLiteral("今の設定で打って試せます。打ったものは学習しません"));
    right->addWidget(trial_);
    layout->addLayout(right, 1);
    list_->setFixedWidth(list_->sizeHintForColumn(0) + 40);
    search_->setFixedWidth(list_->width());
    setCentralWidget(all);
    resize(900, 660);
    list_->setCurrentRow(0);
    list_->setFocus();
    loadWords(true);
    loadLearned(true);
    loadBlocked(true);
    loadNotation();
    loadRomaji();
    loadChords();
    loadLayout();
    loadEncryption();
}

FieldsWidget *SettingsWindow::fieldsOf(SettingsPage page, std::map<std::string, QWidget *> own) {
    return fields_[page] = new FieldsWidget(page, paths_.settings, std::move(own));
}

void SettingsWindow::addPage(SettingsPage page, QWidget *widget) {
    rows_[page] = pages_->addWidget(widget);
    list_->addItem(QString::fromUtf8(nameOf(page)));
}

// A word may have been added, or text learned, while another window had the
// focus.
void SettingsWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        load();
    }
}

void SettingsWindow::load() {
    for (const auto &[page, fields] : fields_) {
        fields->load();
    }
    keys_->load();
    loadWords();
    loadLearned();
    loadBlocked();
    loadNotation();
    loadRomaji();
    loadChords();
    loadLayout();
    loadEncryption();
    data_->load();
    usage_->load();
}

void SettingsWindow::showPage(SettingsPage page) { list_->setCurrentRow(rows_[page]); }

// Searching ---------------------------------------------------------------------

std::vector<SettingsWindow::Place> SettingsWindow::places() const {
    using P = SettingsPage;
    std::vector<Place> all;
    for (const auto &field : settingFields()) {
        const auto fields = fields_.find(field.page);
        QWidget *target = fields != fields_.end() ? fields->second->widgetOf(field.key) : nullptr;
        std::string words = field.key;
        for (const auto &choice : choicesOf(field)) {
            words += std::string(" ") + choice.name;
        }
        all.push_back({QString::fromUtf8(field.label), words, field.page, target, {}});
    }
    for (const auto &[label, page, target] : std::initializer_list<std::tuple<const char *, P, QWidget *>>{
             {"ローマ字表を編集する（キーとかなの割り当て、インポート）", P::Input, romajiEdit_},
             {"かな配列の定義ファイルを読み込む（新下駄、薙刀式、月、飛鳥、NICOLA、やまぶき、紅皿）", P::Input, layoutImport_},
             {"同時に押して語を入れるキーの組を編集する（D+S → です）", P::Input, chordEdit_},
             {"同時押しの判定を自分の指に合わせる", P::Input, chordFit_},
             {"自分の表記を決める（サーバー / サーバ など）", P::Notation, ownNotation_},
             {"表記のひな形から選ぶ（公用文、技術文書、小説）", P::Notation, notationStyles_},
             {"学習した候補から、いつもの表記を探す", P::Notation, notationLearned_},
             {"ユーザー辞書の語を追加・編集・削除する", P::Words, wordTable_->view},
             {"ほかの IME の辞書をファイルから取り込む（インポート）", P::Words, wordImport_},
             {"候補に出さない語をまた出すようにする", P::Blocked, blockedTable_->view},
             {"文章から学ぶ（自分で書いたテキスト、Word、PDF、フォルダー）", P::Learning, learnFrom_},
             {"学習した候補を探して削除する、よく選ぶ候補を見る", P::Learning, learnedTable_->search},
             {"入力した文字数と変換の回数を見る、記録を消す", P::Usage, usage_},
             {"モデルと辞書を取得する、新しくする（ダウンロード）", P::Data, data_},
             {"Aster を新しい版に更新する（アップデート、バージョン）", P::Updates, updates_},
             {"リリースノートを読む（変更点、更新履歴）", P::Updates, updates_},
             {"うまく動かないときに調べる（診断、不具合の報告、モデルや辞書の有無）", P::Diagnosis, diagnosis_},
             {"共有するファイルを暗号化する合言葉を決める", P::Learning, encrypt_},
             {"バックアップをファイルに保存する（暗号化もできる）", P::Other, backUp_},
             {"バックアップをファイルから戻す", P::Other, restore_},
             {"自動バックアップに戻す（復元）", P::Other, backups_}}) {
        all.push_back({QString::fromUtf8(label), {}, page, target, {}});
    }
    for (const auto &action : keyActions()) {
        all.push_back({QStringLiteral("キー: ") + QString::fromUtf8(action.description),
                       std::string("Key") + action.name, P::Keys, nullptr, action.name});
    }
    return all;
}

void SettingsWindow::search() {
    const std::string query = search_->text().toStdString();
    if (trimmed(search_->text()).empty()) {
        if (pages_->currentWidget() == found_) {
            pages_->setCurrentIndex(std::max(list_->currentRow(), 0));
        }
        return;
    }
    foundPlaces_.clear();
    for (auto &place : places()) {
        if (findsSetting(place.label.toStdString() + " " + place.words + " " + nameOf(place.page),
                         query)) {
            foundPlaces_.push_back(std::move(place));
        }
    }
    found_->setRowCount(static_cast<int>(foundPlaces_.size()));
    for (int row = 0; row < found_->rowCount(); ++row) {
        const Place &place = foundPlaces_[static_cast<size_t>(row)];
        found_->setItem(row, 0, new QTableWidgetItem(place.label));
        found_->setItem(row, 1, new QTableWidgetItem(QString::fromUtf8(nameOf(place.page))));
        found_->item(row, 0)->setToolTip(place.label);
    }
    pages_->setCurrentWidget(found_);
}

void SettingsWindow::goTo(const Place &place) {
    const int row = rows_[place.page];
    search_->clear();
    list_->setCurrentRow(row);
    pages_->setCurrentIndex(row);
    if (!place.action.empty()) {
        keys_->select(place.action);
    } else if (place.target) {
        if (auto *scroll = qobject_cast<QScrollArea *>(pages_->currentWidget())) {
            scroll->ensureWidgetVisible(place.target, 50, 120);
        }
        place.target->setFocus();
    }
}

void SettingsWindow::cannotSave(const std::string &path) {
    QMessageBox::critical(this, kTitle, QStringLiteral("保存できません。\n") + qs(path));
}

namespace {

// The search field and the table, then buttons with the status below.
QWidget *tablePage(Table *table, QLabel *status, std::initializer_list<QPushButton *> buttons) {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(table->search);
    layout->addWidget(table->view, 1);
    auto *row = new QHBoxLayout;
    for (auto *button : buttons) {
        row->addWidget(button);
    }
    row->addStretch(1);
    layout->addLayout(row);
    status->setWordWrap(true);
    layout->addWidget(status);
    return page;
}

} // namespace

// The user's words ------------------------------------------------------------

QWidget *SettingsWindow::wordsPage() {
    wordTable_ = new Table({QStringLiteral("読み"), QStringLiteral("語"), QStringLiteral("品詞"),
                            QStringLiteral("コメント")},
                           "words", this);
    wordStatus_ = new QLabel;
    wordStatus_->setObjectName(QStringLiteral("wordStatus"));
    wordAdd_ = button("wordAdd", QStringLiteral("追加(&A)..."));
    wordEdit_ = button("wordEdit", QStringLiteral("編集(&E)..."));
    wordRemove_ = button("wordRemove", QStringLiteral("削除(&D)"));
    wordImport_ = button("wordImport", QStringLiteral("取り込む(&I)..."));
    auto *open = button("openDictionaries", QStringLiteral("用途別の辞書のフォルダーを開く(&F)"));
    connect(wordAdd_, &QPushButton::clicked, this, [this] { addWord(); });
    connect(wordEdit_, &QPushButton::clicked, this, [this] { editWord(); });
    connect(wordRemove_, &QPushButton::clicked, this, [this] { removeWords(); });
    connect(wordImport_, &QPushButton::clicked, this, [this] { importWords(); });
    connect(open, &QPushButton::clicked, this, [this] { openDictionaries(); });
    connect(wordTable_->view, &QTableView::doubleClicked, this, [this] { editWord(); });
    onSelection(wordTable_, [this] {
        const size_t count = wordTable_->selected().size();
        wordEdit_->setEnabled(count == 1);
        wordRemove_->setEnabled(count > 0);
    });
    return tablePage(wordTable_, wordStatus_,
                     {wordAdd_, wordEdit_, wordRemove_, wordImport_, open});
}

void SettingsWindow::loadWords(bool force) {
    UserDictionary dictionary;
    const auto bytes = readFile(paths_.userDictionary);
    const bool readable = bytes && dictionary.assign(*bytes);
    auto words = dictionary.words();
    if (!force && words == words_ && readable == wordAdd_->isEnabled()) {
        return; // (the selection stays)
    }
    words_ = std::move(words);
    std::vector<QStringList> rows;
    rows.reserve(words_.size());
    for (const auto &word : words_) {
        rows.push_back({qs(word.reading), qs(word.text), qs(word.pos), qs(word.comment)});
    }
    wordTable_->fill(std::move(rows));
    wordAdd_->setEnabled(readable);
    wordImport_->setEnabled(readable);
    wordStatus_->setText(
        readable ? QString::number(words_.size()) +
                       QStringLiteral(" 語。ここでの変更はすぐに保存され、次の変換から使われます。")
                 : QStringLiteral("辞書のファイルを読み込めません（文字コードは UTF-8 か UTF-16 です）: ") +
                       qs(paths_.userDictionary));
}

void SettingsWindow::addWord() {
    WordDialog dialog({}, true, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    changeWord(this, paths_.userDictionary, {}, dialog.word());
    loadWords();
    for (size_t i = 0; i < words_.size(); ++i) {
        if (words_[i].reading == dialog.word().reading && words_[i].text == dialog.word().text) {
            wordTable_->select(i);
        }
    }
}

void SettingsWindow::editWord() {
    const auto rows = wordTable_->selected();
    if (rows.size() != 1) {
        return;
    }
    const UserWord old = words_[rows[0]];
    WordDialog dialog(old, false, this);
    if (dialog.exec() != QDialog::Accepted || dialog.word() == old) {
        return;
    }
    changeWord(this, paths_.userDictionary, old, dialog.word());
    loadWords();
    for (size_t i = 0; i < words_.size(); ++i) {
        if (words_[i].reading == dialog.word().reading && words_[i].text == dialog.word().text) {
            wordTable_->select(i);
        }
    }
}

void SettingsWindow::removeWords() {
    std::vector<UserWord> words;
    for (const size_t row : wordTable_->selected()) {
        words.push_back(words_[row]);
    }
    if (words.empty() ||
        QMessageBox::question(this, kTitle,
                              words.size() == 1
                                  ? QStringLiteral("「") + qs(words[0].text) +
                                        QStringLiteral("」を削除しますか？")
                                  : QString::number(words.size()) +
                                        QStringLiteral(" 語を削除しますか？"),
                              QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
    }
    if (removeUserWords(paths_.userDictionary, words) < 0) {
        cannotSave(paths_.userDictionary);
    }
    loadWords();
}

namespace {

// A text of Windows from before UTF-8 (CP932), as most of these files are.
std::optional<std::string> fromShiftJis(const std::string &bytes) {
    QStringDecoder decoder("Shift_JIS");
    if (decoder.isValid()) {
        const QString text = decoder(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())));
        return decoder.hasError() ? std::nullopt : std::optional(text.toStdString());
    }
    const iconv_t to = iconv_open("UTF-8", "CP932"); // (Qt may have been built without ICU)
    if (to == reinterpret_cast<iconv_t>(-1)) {
        return std::nullopt;
    }
    std::string in = bytes, out(bytes.size() * 3 + 1, '\0');
    char *from = in.data(), *into = out.data();
    size_t left = in.size(), room = out.size();
    const bool all = iconv(to, &from, &left, &into, &room) != static_cast<size_t>(-1);
    iconv_close(to);
    out.resize(out.size() - room);
    return all ? std::optional(out) : std::nullopt;
}

} // namespace

void SettingsWindow::importWords() {
    // Those of Mozc, if there are some that are not here yet: nobody needs to look for that file.
    std::vector<UserWord> more;
    QString from;
    for (const auto &[name, file] : findMozc()) {
        for (auto &word : wordsFrom(file).value_or(std::vector<UserWord>())) {
            if (std::none_of(words_.begin(), words_.end(), [&](const UserWord &one) {
                    return one.reading == word.reading && one.text == word.text;
                })) {
                more.push_back(std::move(word));
            }
        }
        from = more.empty() ? from : qs(name);
    }
    if (!more.empty()) {
        QMessageBox box(QMessageBox::Question, kTitle,
                        QStringLiteral("%1 のユーザー辞書に、まだ入っていない語が %2 個あります。取り込みますか？\n"
                                       "（%1 の辞書は、そのまま残ります）")
                            .arg(from)
                            .arg(more.size()),
                        QMessageBox::Cancel, this);
        auto *take = box.addButton(QStringLiteral("取り込む"), QMessageBox::AcceptRole);
        auto *other = box.addButton(QStringLiteral("ほかのファイルを選ぶ..."), QMessageBox::ActionRole);
        take->setObjectName(QStringLiteral("mozcTake"));
        other->setObjectName(QStringLiteral("mozcOther"));
        box.exec();
        if (box.clickedButton() == take) {
            addImported(more);
            return;
        }
        if (box.clickedButton() != other) {
            return;
        }
    }
    const QString path = chooseWords();
    if (path.isEmpty()) {
        return;
    }
    if (path.endsWith(QStringLiteral(".vcf"), Qt::CaseInsensitive)) {
        importContacts(path);
        return;
    }
    const auto words = wordsFrom(pathFromUtf8(path.toStdString()), fromShiftJis);
    if (!words) {
        QMessageBox::warning(
            this, kTitle,
            QStringLiteral("単語が見つかりません。読み、語、品詞をタブで区切ったテキストか、Mozc の user_dictionary.db、"
                           "連絡先の .vcf を選んでください。"));
        return;
    }
    addImported(*words);
}

void SettingsWindow::addImported(const std::vector<UserWord> &words) {
    const int added = addUserWords(paths_.userDictionary, words);
    if (added < 0) {
        cannotSave(paths_.userDictionary);
    }
    loadWords();
    if (added >= 0) {
        wordStatus_->setText(QString::number(added) +
                             QStringLiteral(" 語を取り込みました（登録済みの語を除く）。"));
    }
}

// The names of an address book become a dictionary of their own.
void SettingsWindow::importContacts(const QString &path) {
    const auto bytes = fileContents(pathFromUtf8(path.toStdString()));
    const auto contacts = bytes ? readContacts(*bytes, fromShiftJis) : std::nullopt;
    if (!contacts || contacts->words.empty()) {
        QMessageBox::warning(
            this, kTitle,
            QStringLiteral("読みの付いた名前が見つかりません。連絡先に「よみがな」を入れて、.vcf（vCard）の形で"
                           "書き出したファイルを選んでください。"));
        return;
    }
    const fs::path file = pathFromUtf8(paths_.userDictionary).parent_path() / "dictionaries" / kContactsDictionary;
    UserDictionary before;
    before.load(toU8Path(file));
    ContactsDialog dialog(*contacts, before.size(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const auto words = dialog.chosen();
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (!writeFile(toU8Path(file), dictionaryText(words, "連絡先から取り込んだ名前"))) {
        cannotSave(toU8Path(file));
        return;
    }
    wordStatus_->setText(QStringLiteral("%1 語を、用途別の辞書 contacts.tsv に入れました。次の変換から使われます。")
                             .arg(words.size()));
}

void SettingsWindow::openDictionaries() {
    const fs::path folder = pathFromUtf8(paths_.userDictionary).parent_path() / "dictionaries";
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec || !QDesktopServices::openUrl(QUrl::fromLocalFile(qs(folder.string())))) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("フォルダーを開けません。\n") + qs(folder.string()));
    }
}

// Learning --------------------------------------------------------------------

QWidget *SettingsWindow::learnedPage() {
    learnedTable_ = new Table(
        {QStringLiteral("語"), QStringLiteral("読み"), QStringLiteral("選んだ回数"),
         QStringLiteral("最後に選んだ日")},
        "learned", this);
    learnedKind_ = new QComboBox;
    learnedKind_->setObjectName(QStringLiteral("learnedKind"));
    for (const auto &[kind, name] : UserHistory::unusedKinds()) {
        learnedKind_->addItem(QString::fromUtf8(name), static_cast<int>(kind));
    }
    connect(learnedKind_, &QComboBox::currentIndexChanged, this, [this] { loadLearned(true); });
    auto *all = button("learnedAll", QStringLiteral("表示中をすべて選ぶ(&L)"));
    connect(all, &QPushButton::clicked, learnedTable_->view, [this] {
        learnedTable_->view->selectAll();
        learnedTable_->view->setFocus();
    });
    learnedStatus_ = new QLabel;
    learnedStatus_->setObjectName(QStringLiteral("learnedStatus"));
    forget_ = button("forget", QStringLiteral("選んだものを忘れる(&F)"));
    connect(forget_, &QPushButton::clicked, this, [this] { forget(); });
    onSelection(learnedTable_, [this] { forget_->setEnabled(!learnedTable_->selected().empty()); });
    learnFrom_ = button("learnFrom", QStringLiteral("文章から学ぶ(&T)…"));
    learnFrom_->setToolTip(QStringLiteral(
        "自分で書いた文章（テキスト、Word、PDF など）から、今は違う語に変換される語を探して、"
        "選んだものを覚えます。文章は、このパソコンの外には送りません。"));
    connect(learnFrom_, &QPushButton::clicked, this, [this] { learnFromTexts(false); });
    auto *learnFolder = button("learnFolder", QStringLiteral("フォルダーから学ぶ(&D)…"));
    learnFolder->setToolTip(QStringLiteral(
        "フォルダーの中の文書を、新しいものから調べます。次からは、変わったものだけを調べます。"));
    connect(learnFolder, &QPushButton::clicked, this, [this] { learnFromTexts(true); });
    auto *page = tablePage(learnedTable_, learnedStatus_, {all, forget_, learnFrom_, learnFolder});
    auto *row = new QHBoxLayout;
    auto *label = new QLabel(QStringLiteral("絞り込み(&K)"));
    label->setBuddy(learnedKind_);
    row->addWidget(label);
    row->addWidget(learnedKind_);
    row->addStretch(1);
    static_cast<QVBoxLayout *>(page->layout())->insertLayout(1, row);
    return page;
}

void SettingsWindow::loadLearned(bool force) {
    UserHistory history;
    history.load(paths_.history);
    HistoryChanges::find(paths_.history).apply(history); // (not taken yet)
    auto stats = history.stats(history.size(), static_cast<int64_t>(std::time(nullptr)));
    learnedStatus_->setText(QStringLiteral("学習した候補: %1 件。選んだ回数の合計: %2 回。"
                                           "この 1 週間に選んだ候補: %3 件。")
                                .arg(stats.entries)
                                .arg(stats.choices)
                                .arg(stats.lastWeek));
    const auto kind = static_cast<UserHistory::Unused>(learnedKind_->currentData().toInt());
    std::erase_if(stats.top, [&, now = static_cast<int64_t>(std::time(nullptr))](const auto &entry) {
        return !UserHistory::isUnused(entry, kind, now);
    });
    if (!force && stats.top == learned_) {
        return;
    }
    learned_ = std::move(stats.top);
    std::vector<QStringList> rows;
    rows.reserve(learned_.size());
    for (const auto &entry : learned_) {
        rows.push_back({qs(entry.text), qs(entry.reading), QString::number(entry.count),
                        qs(UserHistory::lastChosen(entry))});
    }
    learnedTable_->fill(std::move(rows));
}

// (The input method has the history in memory: it is left the changes.)
void SettingsWindow::forget() {
    HistoryChanges changes;
    const auto now = static_cast<int64_t>(std::time(nullptr));
    for (const size_t row : learnedTable_->selected()) {
        const auto &entry = learned_[row];
        changes.forgotten.push_back({entry.reading, entry.text, std::max(now, entry.time)});
    }
    if (changes.forgotten.empty()) {
        return;
    }
    constexpr size_t kMany = 10; // (they cannot be taken back)
    if (changes.forgotten.size() > kMany &&
        QMessageBox::question(this, kTitle,
                              QStringLiteral("%1 件の学習を消しますか？元に戻せません。")
                                  .arg(changes.forgotten.size()),
                              QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
    }
    if (!changes.leave(paths_.history)) {
        cannotSave(paths_.history);
    }
    loadLearned();
}

void SettingsWindow::learnFromTexts(bool folder) {
    const QString program = QStandardPaths::findExecutable(QStringLiteral("aster-cli"));
    if (program.isEmpty()) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("aster-cli が見つかりません。fcitx5-aster の"
                                            "パッケージを確かめてください。"));
        return;
    }
    const std::string seenPath = seenDocumentsPath(paths_.history);
    QStringList files;
    if (folder) {
        SeenDocuments seen;
        seen.load(seenPath);
        if (const QString chosen = chooseFolder(qs(seen.folder)); !chosen.isEmpty()) {
            files << chosen;
        }
    } else {
        files = chooseTexts();
    }
    if (files.isEmpty()) {
        return;
    }
    // (As the input method converts.)
    const std::string settings = readFile(paths_.settings).value_or("");
    QStringList arguments =
        chosenFiles([&settings](const std::string &key) { return confValue(settings, key); });
    for (const auto &[key, option] : {std::pair("Threads", "-t"), std::pair("BeamWidth", "-b"),
                                      std::pair("Notation", "--notation")}) {
        if (const std::string value = confValue(settings, key); !value.empty()) {
            arguments << QString::fromLatin1(option) << qs(value);
        }
    }
    if (confValue(settings, "UseGpu") == "True") {
        arguments << QStringLiteral("--gpu");
    }
    if (confValue(settings, "EnableNames") != "False") {
        arguments << QStringLiteral("--names");
    }
    if (confValue(settings, "UseLanguageModel") == "True") {
        arguments << QStringLiteral("--language-model");
    }
    if (const std::string latin = confValue(settings, "LatinNames"); latin != "none") {
        arguments << QStringLiteral("--latin") << (latin.empty() ? QStringLiteral("all") : qs(latin));
    }
    TextWordsDialog dialog(program, arguments << QStringLiteral("--text-words") << files, this);
    const bool accepted = dialog.exec() == QDialog::Accepted;
    // (Words that were not taken are there the next time, too.)
    if (const auto &report = dialog.report(); report.clauses && (accepted || report.words.empty())) {
        report.remember(seenPath, folder ? files.front().toStdString() : std::string());
    }
    if (!accepted) {
        return;
    }
    HistoryChanges changes;
    for (const auto &word : dialog.chosen()) {
        changes.learned.push_back(
            {word.reading, word.text, static_cast<int64_t>(std::time(nullptr)), 1, {}});
    }
    if (!changes.leave(paths_.history)) {
        cannotSave(paths_.history);
    }
    loadLearned();
}

// Words never to offer ----------------------------------------------------------

QWidget *SettingsWindow::blockedPage() {
    blockedTable_ =
        new Table({QStringLiteral("読み"), QStringLiteral("語")}, "blocked", this);
    blockedStatus_ = new QLabel;
    blockedStatus_->setObjectName(QStringLiteral("blockedStatus"));
    unblock_ = button("unblock", QStringLiteral("また候補に出す(&U)"));
    connect(unblock_, &QPushButton::clicked, this, [this] { unblock(); });
    onSelection(blockedTable_, [this] { unblock_->setEnabled(!blockedTable_->selected().empty()); });
    return tablePage(blockedTable_, blockedStatus_, {unblock_});
}

void SettingsWindow::loadBlocked(bool force) {
    BlockList list;
    list.setPath(paths_.blocked);
    list.refresh();
    std::vector<BlockList::Entry> entries(list.entries().begin(), list.entries().end());
    if (!force && entries == blocked_) {
        return;
    }
    blocked_ = std::move(entries);
    std::vector<QStringList> rows;
    for (const auto &[reading, text] : blocked_) {
        rows.push_back(
            {reading.empty() ? QStringLiteral("（すべての読み）") : qs(reading), qs(text)});
    }
    blockedTable_->fill(std::move(rows));
    blockedStatus_->setText(
        QString::number(blocked_.size()) +
        QStringLiteral(" 語。変換中に Ctrl+Shift+Delete で候補に出さないようにした語です。"));
}

void SettingsWindow::unblock() {
    std::set<BlockList::Entry> entries;
    for (const size_t row : blockedTable_->selected()) {
        entries.insert(blocked_[row]);
    }
    BlockList list;
    list.setPath(paths_.blocked);
    if (!list.change({}, entries)) {
        cannotSave(paths_.blocked);
    }
    loadBlocked();
}

// Ways to write words ------------------------------------------------------------

QWidget *SettingsWindow::notationPage() {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    ownNotation_ = button("ownNotationEdit", QStringLiteral("自分の表記(&O)..."));
    connect(ownNotation_, &QPushButton::clicked, this, [this] { editNotation(); });
    auto *ownRow = new QHBoxLayout;
    ownRow->addWidget(ownNotation_);
    ownRow->addWidget(note(QStringLiteral("一覧にない語の表記（サーバー / サーバ など）を決めます。")), 1);
    notationLearned_ = button("notationLearned", QStringLiteral("学習した候補から探す(&L)..."));
    connect(notationLearned_, &QPushButton::clicked, this, [this] { findStyle(); });
    notationStyles_ = button("notationStyles", QStringLiteral("ひな形から選ぶ(&T)..."));
    connect(notationStyles_, &QPushButton::clicked, this, [this] { chooseStyle(); });
    if (notationFile_.isEmpty() || !notation_.load(notationFile_.toStdString())) {
        notationLearned_->setParent(page);
        notationStyles_->setParent(page);
        notationLearned_->hide();
        notationStyles_->hide();
        layout->addWidget(note(QStringLiteral("表記の一覧（notation.tsv）が見つかりません。")));
        layout->addLayout(ownRow);
        layout->addStretch(1);
        return page;
    }
    layout->addWidget(note(QStringLiteral(
        "文の途中の語も、選んだ表記を先に出します（元の表記はその次に残ります）。変更はすぐに保存されます。")));
    auto *list = new QWidget;
    auto *form = new QFormLayout(list);
    for (size_t i = 0; i < notation_.groups().size(); ++i) {
        const auto &group = notation_.groups()[i];
        QStringList names;
        auto *combo = new QComboBox;
        combo->setObjectName(QStringLiteral("notation%1").arg(i));
        combo->setFocusPolicy(Qt::StrongFocus);
        combo->installEventFilter(this); // (see eventFilter)
        combo->addItem(QStringLiteral("（決めない）"));
        for (const auto &one : group.forms) {
            combo->addItem(qs(one.name));
            names << qs(one.name);
        }
        connect(combo, &QComboBox::activated, this,
                [this, i](int chosen) { chooseNotation(i, chosen); });
        form->addRow(names.join(QStringLiteral(" / ")), combo);
        notationForms_.push_back(combo);
    }
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(list);
    layout->addWidget(scroll, 1);
    auto *findRow = new QHBoxLayout;
    findRow->addWidget(notationLearned_);
    findRow->addWidget(notationStyles_);
    findRow->addWidget(note(QStringLiteral("まとめて決めます。変わるものを見てから選べます。")), 1);
    layout->addLayout(findRow);
    layout->addLayout(ownRow);
    return page;
}

// Several ways to write at once: as one writes by what was learned, or as one of some styles has
// it.
void SettingsWindow::findStyle() {
    Dictionary dictionary;
    Connection connection;
    const std::string conf = readFile(paths_.settings).value_or(""), set = confValue(conf, "DictionaryPath");
    const fs::path path = pathFromUtf8(set.empty() ? namedPath("dictionary.tsv") : set);
    if (path.empty() || !dictionary.load(toU8Path(path)) ||
        !connection.load(toU8Path(path.parent_path() / "mozc-connection.txt"),
                         toU8Path(path.parent_path() / "mozc-pos.txt"))) {
        QMessageBox::information(this, kTitle,
                                 QStringLiteral("辞書のデータがありません。「データ」のページで取得してください。"));
        return;
    }
    const LatticeConverter lattice(dictionary, connection);
    UserHistory history;
    history.load(paths_.history);
    std::vector<WrittenText> written;
    for (const auto &entry : history.entries()) {
        written.push_back({entry.reading, entry.text, static_cast<size_t>(std::max(entry.count, 1))});
    }
    const auto own = OwnNotation::load(paths_.notation);
    loadNotation(); // (changed elsewhere meanwhile)
    const auto changes = changesByTexts(
        written, [&conf](const std::string &key) { return confValue(conf, key); }, notation_,
        own.value_or(OwnNotation()), {&dictionary, &connection, &lattice, nullptr});
    if (changes.empty()) {
        QMessageBox::information(
            this, kTitle,
            QStringLiteral("すすめる表記は見つかりませんでした。同じ語を 3 回以上、ほとんど同じ形で選ぶと、出せるようになります。"));
        return;
    }
    StyleDialog dialog(QStringLiteral("学習した候補から探す"),
                       QStringLiteral("これまでに選んだ候補で、ほとんど同じ形で書いていたものです（8 割以上）。"), {},
                       [&changes](size_t) { return changes; }, this);
    if (dialog.exec() == QDialog::Accepted) {
        changeStyle(dialog.chosen());
    }
}

void SettingsWindow::chooseStyle() {
    const std::string conf = readFile(paths_.settings).value_or("");
    const auto own = OwnNotation::load(paths_.notation);
    loadNotation();
    StyleDialog dialog(
        QStringLiteral("ひな形から選ぶ"),
        QStringLiteral("文書の種類に合わせて、表記の設定をまとめて変えます。変えたくないものは、印を外してください。"),
        writingStyles(),
        [&](size_t style) {
            return changesForStyle(
                style, [&conf](const std::string &key) { return confValue(conf, key); }, notation_,
                own.value_or(OwnNotation()));
        },
        this);
    if (dialog.exec() == QDialog::Accepted) {
        changeStyle(dialog.chosen());
    }
}

void SettingsWindow::changeStyle(const std::vector<StyleChange> &changes) {
    auto text = readFile(paths_.settings);
    const auto own = OwnNotation::load(paths_.notation);
    if (!text || !own) {
        cannotSave(text ? paths_.notation : paths_.settings);
        return;
    }
    notation_.prefer(confValue(*text, "Notation"));
    const StyleResult result = withStyleChanges(changes, notation_, *own);
    for (const auto &[key, value] : result.settings) {
        *text = withConfValue(*text, key, value);
    }
    if (result.own && !writeFile(paths_.notation, result.own->text())) {
        cannotSave(paths_.notation);
    } else if (!result.settings.empty() && !writeFile(paths_.settings, *text)) {
        cannotSave(paths_.settings);
    } else {
        reloadFcitx();
    }
    loadNotation();
    for (const auto &[page, fields] : fields_) {
        fields->load();
    }
}

// The user's own ways to write words.
void SettingsWindow::editNotation() {
    auto own = OwnNotation::load(paths_.notation);
    if (!own) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("ファイルを読み込めません。\n") + qs(paths_.notation));
        return;
    }
    NotationDialog dialog(*own, this);
    dialog.save = [&] {
        if (!writeFile(paths_.notation, own->text())) {
            cannotSave(paths_.notation);
            return false;
        }
        reloadFcitx();
        return true;
    };
    dialog.exec();
}

void SettingsWindow::loadNotation() {
    notation_.prefer(confValue(readFile(paths_.settings).value_or(""), "Notation"));
    for (size_t i = 0; i < notationForms_.size(); ++i) {
        const auto &preferred = notation_.groups()[i].preferred;
        notationForms_[i]->setCurrentIndex(preferred ? static_cast<int>(*preferred) + 1 : 0);
    }
}

void SettingsWindow::chooseNotation(size_t group, int form) {
    loadNotation(); // (changed elsewhere meanwhile)
    const auto text = readFile(paths_.settings);
    const std::string names = notation_.settingWith(
        group, form > 0 ? std::optional<size_t>(static_cast<size_t>(form) - 1) : std::nullopt);
    if (!text || !writeFile(paths_.settings, withConfValue(*text, "Notation", names))) {
        cannotSave(paths_.settings);
    } else {
        reloadFcitx();
    }
    loadNotation();
}

// The tables of romaji and of chords ---------------------------------------------

namespace {

// A choice with a button, and what there is to tell below.
QWidget *tableRow(const QString &title, QComboBox *table, QPushButton *edit, QLabel *status,
                  const QString &about) {
    auto *widget = new QWidget;
    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *row = new QHBoxLayout;
    auto *label = new QLabel(title);
    label->setBuddy(table);
    row->addWidget(label);
    row->addWidget(table, 1);
    row->addWidget(edit);
    layout->addLayout(row);
    layout->addWidget(status);
    auto *text = note(about);
    text->setContentsMargins(24, 0, 24, 4);
    layout->addWidget(text);
    widget->setFocusProxy(table);
    return widget;
}

} // namespace

// What the page of diagnostics looks at.
Installed SettingsWindow::installed(const std::string &data) const {
    Installed what;
    what.system = QStringLiteral("%1、%2、Qt %3")
                      .arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(),
                           QString::fromLatin1(qVersion()))
                      .toStdString();
    what.data = [data](const std::string &name) {
        std::error_code ec;
        const std::string own = data + "/" + name;
        return fs::exists(pathFromUtf8(own), ec)
                   ? own
                   : QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                            QStringLiteral("aster/") + qs(name))
                         .toStdString();
    };
    what.fetch = "「データ」のページで取得してください。";
    what.setting = [this](const std::string &key) {
        const std::string value = confValue(readFile(paths_.settings).value_or(""), key);
        return key == "ModelPath" || key == "DictionaryPath" ? inHome(value) : value;
    };
    what.table = [this](const std::string &key, const std::string &name) {
        return key == "RomajiTable"           ? romajiPath(name)
               : key == "KanaLayout" ? (name == kOwnKanaLayout ? paths_.layout : namedPath(name))
               : name == kStandardChordTable ? chordsFile_.toStdString()
               : name == kOwnChordTable      ? paths_.chords
                                             : namedPath(name);
    };
    what.gpuState = data + "/gpu-state.txt";
    what.history = paths_.history;
    what.userDictionary = paths_.userDictionary;
    what.home = QDir::homePath().toStdString();
    return what;
}

QWidget *SettingsWindow::romajiRow() {
    romajiTable_ = new QComboBox;
    romajiTable_->setObjectName(QStringLiteral("romajiTable"));
    romajiTable_->setFocusPolicy(Qt::StrongFocus);
    romajiTable_->installEventFilter(this); // (see eventFilter)
    romajiEdit_ = button("romajiEdit", QStringLiteral("編集(&E)..."));
    connect(romajiTable_, &QComboBox::activated, this, [this] {
        chooseRomaji(romajiTable_->currentData().toString().toStdString());
    });
    connect(romajiEdit_, &QPushButton::clicked, this, [this] { editRomaji(); });
    romajiStatus_ = note(QString());
    romajiStatus_->setObjectName(QStringLiteral("romajiStatus"));
    return tableRow(qs(settingLabel("RomajiTable")), romajiTable_, romajiEdit_, romajiStatus_,
                    QStringLiteral("標準や AZIK を編集して保存すると、元の表は変えずに「自分の表」を作って"
                                   "切り替えます。同時押しと、手がずれた入力の補正は、標準の表と、それに足した表で働きます。"));
}

QWidget *SettingsWindow::chordRow() {
    chordTable_ = new QComboBox;
    chordTable_->setObjectName(QStringLiteral("chordTable"));
    chordTable_->setFocusPolicy(Qt::StrongFocus);
    chordTable_->installEventFilter(this);
    chordEdit_ = button("chordEdit", QStringLiteral("編集(&O)..."));
    connect(chordTable_, &QComboBox::activated, this, [this] {
        chooseChords(chordTable_->currentData().toString().toStdString());
    });
    connect(chordEdit_, &QPushButton::clicked, this, [this] { editChords(); });
    chordStatus_ = note(QString());
    chordStatus_->setObjectName(QStringLiteral("chordStatus"));
    return tableRow(qs(settingLabel("ChordTable")), chordTable_, chordEdit_, chordStatus_,
                    QStringLiteral("D と S を同時に押すと「です」のように、語を 1 回で入れるための表です。"
                                   "付属の表を編集して保存すると、「自分の表」を作って切り替えます。"
                                   "上の「ローマ字のキーを同時に押して入力する」を有効にすると働きます。"));
}

QWidget *SettingsWindow::layoutRow() {
    layoutTable_ = new QComboBox;
    layoutTable_->setObjectName(QStringLiteral("kanaLayout"));
    layoutTable_->setFocusPolicy(Qt::StrongFocus);
    layoutTable_->installEventFilter(this);
    layoutImport_ = button("layoutImport", QStringLiteral("ファイルから読み込む(&Y)..."));
    connect(layoutTable_, &QComboBox::activated, this, [this] {
        chooseTable("KanaLayout", layoutTable_->currentData().toString().toStdString());
        loadLayout();
    });
    connect(layoutImport_, &QPushButton::clicked, this, [this] { importLayout(); });
    layoutStatus_ = note(QString());
    layoutStatus_->setObjectName(QStringLiteral("layoutStatus"));
    return tableRow(qs(settingLabel("KanaLayout")), layoutTable_, layoutImport_, layoutStatus_,
                    QStringLiteral("新下駄配列、薙刀式、月配列、飛鳥配列などの定義ファイル（やまぶきの .yab、紅皿の "
                                   ".bnz）でかなを打ちます。有効にすると、上の「入力方式」、ローマ字表、同時押し、"
                                   "親指シフトは使いません。親指キーは、下の「左親指キー」と「右親指キー」です。"));
}

void SettingsWindow::loadLayout() {
    const std::string name = confValue(readFile(paths_.settings).value_or(""), "KanaLayout");
    std::error_code ec;
    layoutTable_->clear();
    layoutTable_->addItem(QStringLiteral("使わない"), QString());
    if (name == kOwnKanaLayout || fs::exists(pathFromUtf8(paths_.layout), ec)) {
        const auto own = KanaLayout::load(paths_.layout);
        layoutTable_->addItem(own && !own->name().empty() ? qs(own->name()) : QStringLiteral("自分の配列"),
                              QString::fromLatin1(kOwnKanaLayout));
    }
    if (layoutTable_->findData(qs(name)) < 0) {
        layoutTable_->addItem(qs(name), qs(name));
    }
    layoutTable_->setCurrentIndex(layoutTable_->findData(qs(name)));
    QString status;
    if (!name.empty()) {
        const auto layout = KanaLayout::load(name == kOwnKanaLayout ? paths_.layout : namedPath(name));
        status = layout ? qs(describeLayout(*layout))
                        : QStringLiteral("この配列のファイルを読み込めません。「入力方式」のとおりに打ちます。");
    }
    layoutStatus_->setText(status);
    layoutStatus_->setVisible(!status.isEmpty());
}

// A copy of the file is kept, in UTF-8, and used from now on.
void SettingsWindow::importLayout() {
    const QString file = chooseLayoutFile();
    if (file.isEmpty()) {
        return;
    }
    const auto bytes = fileContents(pathFromUtf8(file.toStdString()));
    auto text = bytes ? decodeText(*bytes) : std::nullopt;
    if (bytes && !text) {
        text = fromShiftJis(*bytes);
    }
    const auto layout = text ? KanaLayout::parse(*text) : nullptr;
    if (!layout) {
        QMessageBox::warning(this, kTitle,
                             text ? QStringLiteral("かな配列の定義が見つかりません。やまぶきの .yab か、紅皿の .bnz の"
                                                   "ファイルを選んでください。")
                                  : QStringLiteral("ファイルを読み込めません。UTF-8 か UTF-16、Shift_JIS のファイルを"
                                                   "選んでください。"));
        return;
    }
    if (!writeFile(paths_.layout, *text)) {
        cannotSave(paths_.layout);
        return;
    }
    if (confValue(readFile(paths_.settings).value_or(""), "KanaLayout") == kOwnKanaLayout) {
        reloadFcitx(); // (the setting is the same, the file is not)
    } else {
        chooseTable("KanaLayout", kOwnKanaLayout);
    }
    loadLayout();
}

std::string SettingsWindow::romajiPath(const std::string &name) const {
    return name == "azik"            ? azikFile_.toStdString()
           : name == kOwnRomajiTable ? paths_.romaji
                                     : namedPath(name);
}

void SettingsWindow::loadRomaji() {
    romajiName_ = confValue(readFile(paths_.settings).value_or(""), "RomajiTable");
    const bool own = RomajiTable::load(paths_.romaji) != nullptr;
    romajiTable_->clear();
    romajiTable_->addItem(QStringLiteral("標準"), QString());
    if (!azikFile_.isEmpty() || romajiName_ == "azik") {
        romajiTable_->addItem(QStringLiteral("AZIK"), QStringLiteral("azik"));
    }
    if (own || romajiName_ == kOwnRomajiTable) {
        romajiTable_->addItem(QStringLiteral("自分の表"), qs(kOwnRomajiTable));
    }
    if (romajiTable_->findData(qs(romajiName_)) < 0) {
        romajiTable_->addItem(qs(romajiName_), qs(romajiName_));
    }
    romajiTable_->setCurrentIndex(romajiTable_->findData(qs(romajiName_)));
    const bool usable = romajiName_.empty() || RomajiTable::load(romajiPath(romajiName_));
    romajiEdit_->setEnabled(usable);
    romajiStatus_->setText(usable ? QString()
                                  : QStringLiteral("この表のファイルを読み込めないので、標準の表を使っています。"));
    romajiStatus_->setVisible(!usable);
}

bool SettingsWindow::chooseTable(const char *key, const std::string &name) {
    const auto text = readFile(paths_.settings);
    const bool saved = text && (confValue(*text, key) == name ||
                                writeFile(paths_.settings, withConfValue(*text, key, name)));
    if (!saved) {
        cannotSave(paths_.settings);
    } else {
        reloadFcitx();
    }
    return saved;
}

bool SettingsWindow::chooseRomaji(const std::string &name) {
    const bool saved = chooseTable("RomajiTable", name);
    loadRomaji();
    return saved;
}

void SettingsWindow::editRomaji() {
    loadRomaji(); // (changed elsewhere meanwhile)
    const std::string name = romajiName_;
    RomajiEditor editor(readFile(azikFile_.toStdString()).value_or(""));
    if (name == "azik" ? !editor.start(RomajiEditor::Base::Azik)
                       : !name.empty() && !editor.open(readFile(romajiPath(name)).value_or(""))) {
        return; // (the button is disabled)
    }
    RomajiDialog dialog(editor, this);
    dialog.save = [&] { return saveRomaji(&dialog, editor, name == kOwnRomajiTable); };
    dialog.exec();
}

bool SettingsWindow::saveRomaji(QWidget *parent, const RomajiEditor &editor, bool own) {
    std::error_code ec;
    const fs::path path = pathFromUtf8(paths_.romaji);
    if (!editor.changed()) { // (never so without a base)
        if (!chooseRomaji(editor.base() == RomajiEditor::Base::Azik ? "azik" : "")) {
            return false;
        }
        if (own) {
            fs::remove(linkTarget(path), ec);
            loadRomaji();
        }
        return true;
    }
    if (!own && fs::exists(path, ec) &&
        QMessageBox::question(parent, kTitle,
                              QStringLiteral("前に作った「自分の表」があります。この表に置き換えますか？"),
                              QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return false;
    }
    if (!writeFile(paths_.romaji, editor.text())) {
        cannotSave(paths_.romaji);
        return false;
    }
    return chooseRomaji(kOwnRomajiTable);
}

void SettingsWindow::loadChords() {
    const std::string name = confValue(readFile(paths_.settings).value_or(""), "ChordTable");
    std::error_code ec;
    chordTable_->clear();
    chordTable_->addItem(QStringLiteral("使わない"), QString());
    chordTable_->addItem(QStringLiteral("付属の表"), QString::fromLatin1(kStandardChordTable));
    if (name == kOwnChordTable || fs::exists(pathFromUtf8(paths_.chords), ec)) {
        chordTable_->addItem(QStringLiteral("自分の表"), QString::fromLatin1(kOwnChordTable));
    }
    if (chordTable_->findData(qs(name)) < 0) {
        chordTable_->addItem(qs(name), qs(name));
    }
    chordTable_->setCurrentIndex(chordTable_->findData(qs(name)));
    QString status;
    if (!name.empty()) {
        const auto table = ChordTable::load(name == kStandardChordTable ? chordsFile_.toStdString()
                                            : name == kOwnChordTable    ? paths_.chords
                                                                        : namedPath(name));
        status = table ? qs(describeChords(*table))
                       : QStringLiteral("この表のファイルを読み込めないか、使える組が 1 つもありません。");
    }
    chordStatus_->setText(status);
    chordStatus_->setVisible(!status.isEmpty());
}

bool SettingsWindow::chooseChords(const std::string &name) {
    const bool saved = chooseTable("ChordTable", name);
    loadChords();
    return saved;
}

// The user's own table: at first a copy of the one that comes with Aster.
void SettingsWindow::editChords() {
    const std::string standard = readFile(chordsFile_.toStdString()).value_or("");
    std::error_code ec;
    const bool there = fs::exists(pathFromUtf8(paths_.chords), ec);
    const auto own = there ? readFile(paths_.chords) : std::optional(standard);
    if (!own) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("ファイルを読み込めません。\n") + qs(paths_.chords));
        return;
    }
    ChordEditor editor(standard, *own);
    ChordDialog dialog(editor, this);
    dialog.save = [&] {
        if (!writeFile(paths_.chords, editor.text())) {
            cannotSave(paths_.chords);
            return false;
        }
        return chooseChords(kOwnChordTable);
    };
    dialog.suggest = [&] {
        UserHistory history;
        history.load(paths_.history);
        std::vector<std::pair<std::string, size_t>> readings;
        for (const auto &entry : history.entries()) {
            readings.emplace_back(entry.reading, static_cast<size_t>(entry.count));
        }
        return suggestChords(readings, editor);
    };
    dialog.openText = [&] {
        if (!openText(paths_.chords)) {
            QMessageBox::warning(
                &dialog, kTitle,
                QStringLiteral("ファイルを開けません。テキストエディターで開いてください。\n") +
                    qs(paths_.chords));
        }
    };
    dialog.exec();
}

// The times of keys pressed together, of the layout or of romaji.
void SettingsWindow::fitChords() {
    const std::string conf = readFile(paths_.settings).value_or("");
    const std::string layoutName = confValue(conf, "KanaLayout"), table = confValue(conf, "ChordTable");
    auto key = [&conf](const char *name, const char *usual) {
        const auto lists = confSetting(conf, name);
        return parseKeyBinding(lists ? *lists : usual);
    };
    TimingDialog dialog(
        layoutName.empty() ? nullptr
                           : KanaLayout::load(layoutName == kOwnKanaLayout ? paths_.layout
                                                                           : namedPath(layoutName)),
        table.empty() ? nullptr
                      : ChordTable::load(table == kStandardChordTable ? chordsFile_.toStdString()
                                         : table == kOwnChordTable    ? paths_.chords
                                                                      : namedPath(table)),
        ChordTiming::parse(confValue(conf, "ChordTiming")).value_or(ChordTiming()),
        key("ThumbLeftKey", "Muhenkan"), key("ThumbRightKey", "Henkan"), this);
    if (dialog.exec() == QDialog::Accepted) {
        chooseTable("ChordTiming", dialog.found.text());
        fields_[SettingsPage::Input]->load();
    }
}

// A setting as it is in the file by now.
std::string SettingsWindow::settingNow(const std::string &key) const {
    const auto *field = settingField(key);
    const std::string conf = readFile(paths_.settings).value_or("");
    if (!field && key.starts_with("Key")) { // (those of an action, in one line)
        const auto keys = confList(conf, "Keys", key.substr(3));
        return keys ? joinedKeys(*keys) : std::string();
    }
    return field ? settingIn(conf, *field) : confValue(conf, key);
}

TrialWidget *SettingsWindow::makeTrial(SettingValue value, QWidget *parent) {
    TrialWidget::Settings settings;
    settings.config = [this, value](SessionConfig &config) {
        readSettings(value, config);
        if (const std::string name = value("RomajiTable"); !name.empty()) {
            config.romajiTable = RomajiTable::load(romajiPath(name), config.keepRepeats);
        }
        if (const std::string name = value("KanaLayout"); !name.empty()) {
            setKanaLayout(KanaLayout::load(name == kOwnKanaLayout ? paths_.layout : namedPath(name)), config);
        }
        readSymbols(value, config);
        if (const std::string name = value("ChordTable"); !name.empty()) {
            config.chordTable = ChordTable::load(name == kStandardChordTable ? chordsFile_.toStdString()
                                                 : name == kOwnChordTable    ? paths_.chords
                                                                             : namedPath(name));
        }
        for (const auto &action : keyActions()) {
            if (const std::string keys = value(std::string("Key") + action.name); !keys.empty()) {
                config.keymap.set(action.action, parseKeyBindings(keys));
            }
        }
    };
    settings.arguments = [this, value] {
        QStringList arguments = chosenFiles(value);
        if (const std::string preferred = value("Notation"); !preferred.empty()) {
            arguments << QStringLiteral("--notation") << qs(preferred);
        }
        if (const std::string numbers = value("NumberStyle"); !numbers.empty() && numbers != "keep") {
            arguments << QStringLiteral("--numbers") << qs(numbers);
        }
        if (const std::string latin = value("LatinNames"); latin != "none") {
            arguments << QStringLiteral("--latin") << (latin.empty() ? QStringLiteral("all") : qs(latin));
        }
        if (value("EnableNames") != "false") {
            arguments << QStringLiteral("--names");
        }
        if (value("UseLanguageModel") == "true") {
            arguments << QStringLiteral("--language-model");
        }
        if (const std::string name = value("RomajiTable"); !name.empty()) {
            if (value("KeepRepeatedLetters") == "true") {
                arguments << QStringLiteral("--keep-repeats");
            }
            arguments << QStringLiteral("--table") << qs(romajiPath(name));
        }
        return arguments;
    };
    return new TrialWidget(std::move(settings), parent);
}

void SettingsWindow::openGuide() {
    GuideDialog dialog([this](const std::string &key) { return settingNow(key); },
                       [this](SettingValue value, QWidget *parent) {
                           return makeTrial(std::move(value), parent);
                       },
                       this);
    dialog.save = [this](const std::map<std::string, std::string> &changes) {
        auto conf = readFile(paths_.settings);
        for (const auto &[key, value] : changes) {
            // (Fcitx5 writes a choice as it is, and true as True.)
            const auto *field = settingField(key);
            if (!field && key.starts_with("Key")) {
                conf = conf ? std::optional(withKeys(*conf, key.substr(3), value)) : conf;
                continue;
            }
            const std::string written = value.empty() && field ? field->fallback : value;
            conf = conf ? std::optional(withConfValue(*conf, key, written == "true"    ? "True"
                                                                  : written == "false" ? "False"
                                                                                       : written))
                        : conf;
        }
        if (!conf || (!changes.empty() && !writeFile(paths_.settings, *conf))) {
            cannotSave(paths_.settings);
            return false;
        }
        reloadFcitx();
        for (const auto &[page, fields] : fields_) {
            fields->load();
        }
        keys_->load();
        trial_->reload();
        return true;
    };
    dialog.exec();
}

// Pages with something to tell ------------------------------------------------------

QWidget *SettingsWindow::assistantPage() {
    auto *widget = new QWidget;
    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(16);
    layout->addWidget(note(QStringLiteral(
        "ollama や llama-server などで、このパソコンで動かしている LLM を使います。文章を選択して Alt+; を押し、"
        "「LLM で書き換える」を選ぶと、誤字を直す・丁寧にする・短くする・自分の指示などから選べます。"
        "「操作の一覧」からは、続きや、コピーした文章への返信も書かせられます。\n\n"
        "送るのは、そのために使う文章と指示だけです。ほかのパソコンには送りません。")));
    layout->addWidget(fieldsOf(SettingsPage::Assistant));
    return scrolled(widget);
}

QWidget *SettingsWindow::appsPage() {
    auto *widget = new QWidget;
    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(16);
    layout->addWidget(note(QStringLiteral(
        "アプリの名前は、カンマで区切っていくつでも書けます。名前は、端末で fcitx5-diagnose を実行すると、"
        "出力の program: で確かめられます。")));
    layout->addWidget(fieldsOf(SettingsPage::Apps));
    return scrolled(widget);
}

QWidget *SettingsWindow::otherPage() {
    auto *widget = new QWidget;
    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(16);
    layout->addWidget(fieldsOf(SettingsPage::Other));
    auto *box = new QGroupBox(QStringLiteral("バックアップ"));
    auto *inner = new QVBoxLayout(box);
    inner->addWidget(note(QStringLiteral(
        "設定、ユーザー辞書、用途別の辞書、学習した候補、候補に出さない語、自分の表（ローマ字、同時押し）を、1 つのファイルに保存します。"
        "ほかのパソコンに移すときや、入れ直すときに使えます。\n\n"
        "打った言葉（学習した候補）が入ります。合言葉を決めると暗号化して、合言葉なしでは読めなくします。")));
    backUp_ = button("backUp", QStringLiteral("バックアップを保存(&S)..."));
    restore_ = button("restore", QStringLiteral("バックアップから戻す(&R)..."));
    connect(backUp_, &QPushButton::clicked, this, [this] { backUp(); });
    connect(restore_, &QPushButton::clicked, this, [this] { restoreBackup(chooseBackup({})); });
    auto *row = new QHBoxLayout;
    row->addWidget(backUp_);
    row->addWidget(restore_);
    row->addStretch(1);
    inner->addLayout(row);
    backups_ = new QComboBox;
    backups_->setObjectName(QStringLiteral("backups"));
    restoreMade_ = button("restoreMade", QStringLiteral("これに戻す(&B)..."));
    connect(restoreMade_, &QPushButton::clicked, this,
            [this] { restoreBackup(backups_->currentData().toString()); });
    auto *made = new QHBoxLayout;
    auto *label = new QLabel(QStringLiteral("自動バックアップ:"));
    label->setBuddy(backups_);
    made->addWidget(label);
    made->addWidget(backups_);
    made->addWidget(restoreMade_);
    made->addStretch(1);
    inner->addLayout(made);
    loadBackups();
    layout->addWidget(box);
    return scrolled(widget);
}

// Backup ----------------------------------------------------------------------

void SettingsWindow::backUp() {
    PassphraseDialog asked(
        PassphraseDialog::Kind::NewOrNone, QStringLiteral("バックアップの保存"),
        QStringLiteral("暗号化するときは、合言葉を入れてください。忘れると、戻せなくなります。\n"
                       "空のままにすると、暗号化せずに保存します。"),
        this);
    if (asked.exec() != QDialog::Accepted) {
        return;
    }
    const std::string passphrase = asked.passphrase();
    const QString path = chooseBackup(passphrase.empty() ? QStringLiteral("aster-backup.txt")
                                                         : QStringLiteral("aster-backup.enc"));
    if (path.isEmpty()) {
        return;
    }
    switch (backup::save(paths_, path.toStdString(), passphrase)) {
    case backup::Error::None:
        QMessageBox::information(
            this, kTitle,
            passphrase.empty()
                ? QStringLiteral("バックアップを保存しました。暗号化していないので、置き場所に注意してください。")
                : QStringLiteral("バックアップを暗号化して保存しました。戻すときに、合言葉が要ります。"));
        break;
    case backup::Error::CannotWrite:
        QMessageBox::critical(this, kTitle, QStringLiteral("ファイルに書き込めません。"));
        break;
    default:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("Aster の設定か辞書のファイルを読み込めません。"));
        break;
    }
}

// Those that Aster made by itself.
void SettingsWindow::loadBackups() {
    backups_->clear();
    for (const auto &made : backup::madeBackups(backup::autoFolder(paths_.history))) {
        backups_->addItem(qs(backup::nameOf(made)), qs(made.file));
    }
    const bool any = backups_->count() > 0;
    if (!any) {
        backups_->addItem(QStringLiteral("まだありません"));
    }
    backups_->setEnabled(any);
    restoreMade_->setEnabled(any);
}

void SettingsWindow::restoreBackup(const QString &path) {
    if (path.isEmpty() ||
        QMessageBox::question(
            this, kTitle,
            QStringLiteral("辞書、学習した候補、候補に出さない語は、今あるものに加えます（消しません）。\n"
                           "設定と、自分の表（ローマ字、同時押し、かな配列、表記）は、バックアップのものに置き換えます"
                           "（直前のものは、名前の最後に .bak を付けて残します）。\n\n"
                           "バックアップから戻しますか？"),
            QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
    }
    backup::Restored done;
    auto error = backup::restore(paths_, path.toStdString(), &done);
    QString about = QStringLiteral("このバックアップは暗号化されています。合言葉を入れてください。");
    while (error == backup::Error::Encrypted || error == backup::Error::WrongPassphrase) {
        PassphraseDialog asked(PassphraseDialog::Kind::Known, QStringLiteral("バックアップから戻す"), about, this);
        if (asked.exec() != QDialog::Accepted) {
            return;
        }
        error = backup::restore(paths_, path.toStdString(), &done, asked.passphrase());
        about = QStringLiteral("この合言葉では読めません（合言葉が違うか、ファイルが壊れています）。もう一度入れてください。");
    }
    if (done.settings || done.romaji || done.chords || done.notation || done.layout) {
        reloadFcitx();
    }
    load();
    switch (error) {
    case backup::Error::None:
        QMessageBox::information(
            this, kTitle,
            QStringLiteral("バックアップから戻しました。\n加えたもの: ユーザー辞書 %1 語、用途別の辞書 %2 個、"
                           "候補に出さない語 %3 語。学習した候補 %4 件を、今あるものと合わせました。")
                    .arg(done.words)
                    .arg(done.dictionaries)
                    .arg(done.blocked)
                    .arg(done.learned) +
                (done.otherSettings
                     ? QStringLiteral("\n設定は、ほかの OS のものなので使いませんでした。")
                     : QString()));
        break;
    case backup::Error::CannotRead:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("バックアップか、Aster の設定か辞書のファイルを読み込めません。"
                                             "何も変えていません。"));
        break;
    case backup::Error::Damaged:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("ファイルが壊れているか、Aster のバックアップではありません。"
                                             "何も変えていません。"));
        break;
    case backup::Error::Newer:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("新しい版の Aster のバックアップです。Aster を更新してください。"
                                             "何も変えていません。"));
        break;
    case backup::Error::CannotWrite:
        QMessageBox::critical(this, kTitle,
                              QStringLiteral("一部のファイルに書き込めませんでした。"));
        break;
    case backup::Error::Encrypted:
    case backup::Error::WrongPassphrase: break; // (asked for above)
    }
}

// The encryption of the files to share --------------------------------------------

QWidget *SettingsWindow::encryptionRow() {
    auto *widget = new QWidget;
    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(24, 0, 24, 0);
    encryption_ = note({});
    encryption_->setObjectName(QStringLiteral("encryption"));
    layout->addWidget(encryption_);
    encrypt_ = button("encrypt", {});
    stopEncrypting_ = button("stopEncrypting", QStringLiteral("暗号化をやめる..."));
    connect(encrypt_, &QPushButton::clicked, this, [this] { encrypt(); });
    connect(stopEncrypting_, &QPushButton::clicked, this, [this] { stopEncrypting(); });
    auto *row = new QHBoxLayout;
    row->addWidget(encrypt_);
    row->addWidget(stopEncrypting_);
    row->addStretch(1);
    layout->addLayout(row);
    return widget;
}

std::string SettingsWindow::sharedFolder() const {
    const std::string folder = confValue(readFile(paths_.settings).value_or(""), "SyncFolder");
    return inHome(folder);
}

void SettingsWindow::loadEncryption() {
    const SyncLook look = lookAtSync(paths_.history, sharedFolder());
    encryption_->setText(qs(syncLookText(look)));
    encrypt_->setText(look.encrypted    ? QStringLiteral("合言葉を変える(&W)...")
                      : look.locked > 0 ? QStringLiteral("合言葉を入れる(&W)...")
                                        : QStringLiteral("合言葉を決めて暗号化する(&W)..."));
    encrypt_->setEnabled(look.folder);
    stopEncrypting_->setVisible(look.encrypted);
}

void SettingsWindow::encrypt() {
    const std::string folder = sharedFolder();
    const QString title = QStringLiteral("共有するファイルの暗号化");
    while (true) {
        PassphraseDialog asked(
            PassphraseDialog::Kind::New, title,
            QStringLiteral("学習とユーザー辞書を共有するファイルを、合言葉なしでは読めなくします。\n"
                           "ほかの端末で決めた合言葉があれば、同じものを入れてください。共有するすべての"
                           "端末に、Aster 0.26 以降と、同じ合言葉が要ります。"),
            this);
        if (asked.exec() != QDialog::Accepted) {
            return;
        }
        auto joined = joinSync(paths_.history, folder, asked.passphrase());
        if (joined == SyncJoin::Wrong) {
            QMessageBox box(QMessageBox::Question, title,
                            QStringLiteral("この合言葉では、ほかの端末のファイルを読めません。\n\n"
                                           "新しい合言葉に変えるなら、ほかの端末でも同じように変えてください。"
                                           "変えるまで、その端末とは共有できません。"),
                            QMessageBox::Cancel, this);
            auto *again = box.addButton(QStringLiteral("入れ直す"), QMessageBox::RejectRole);
            const auto *change = box.addButton(QStringLiteral("この合言葉に変える"), QMessageBox::AcceptRole);
            box.button(QMessageBox::Cancel)->setText(QStringLiteral("キャンセル"));
            box.setDefaultButton(again);
            box.exec();
            if (box.clickedButton() == again) {
                continue;
            }
            if (box.clickedButton() != change) {
                return;
            }
            joined = joinSync(paths_.history, folder, asked.passphrase(), true);
        }
        if (joined == SyncJoin::NoFolder) {
            QMessageBox::critical(this, title, QStringLiteral("共有するフォルダーがありません。\n") + qs(folder));
        } else if (joined != SyncJoin::Done) {
            QMessageBox::critical(this, title, QStringLiteral("鍵を保存できません。\n") +
                                                   qs(syncKeyPath(paths_.history)));
        }
        break;
    }
    reloadFcitx();
    loadEncryption();
}

void SettingsWindow::stopEncrypting() {
    if (QMessageBox::question(
            this, kTitle,
            QStringLiteral("共有するファイルの暗号化をやめます。フォルダーを見られる人が、学習した語とユーザー辞書を"
                           "読めるようになります。\n\nほかの端末でもやめるまで、この端末は共有しません。"),
            QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
    }
    if (!leaveSync(paths_.history, sharedFolder())) {
        cannotSave(syncKeyPath(paths_.history));
    }
    reloadFcitx();
    loadEncryption();
}

// The wheel goes through the list, not through the forms of the word under
// the pointer.
bool SettingsWindow::eventFilter(QObject *object, QEvent *event) {
    if (event->type() == QEvent::Wheel && qobject_cast<QComboBox *>(object)) {
        event->ignore();
        return true;
    }
    return QMainWindow::eventFilter(object, event);
}

} // namespace aster
