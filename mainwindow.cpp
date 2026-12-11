#include "mainwindow.h"
#include "fileparser.h"

#include <QCloseEvent>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextStream>
#include <QThread>
#include <QVBoxLayout>

#include <QtConcurrent/QtConcurrentRun>
#include <QRandomGenerator>

MainWindow::MainWindow(QWidget *parent)
    : QWidget(parent)
{
    setupUi();
    setupThread();
    setBusy(false);
    log(QStringLiteral("[GUI] GUI-поток: %1. Рабочий поток создан отдельно.")
            .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()), 0, 16));
}

MainWindow::~MainWindow()
{
    shutdownThread();
    qDebug() << "[GUI] MainWindow уничтожено";
}

void MainWindow::setupUi()
{
    setWindowTitle(QStringLiteral("Парсер файла в отдельном потоке — QThread + moveToThread"));
    resize(760, 640);

    m_rootLayout = new QVBoxLayout(this);
    m_rootLayout->setContentsMargins(12, 12, 12, 12);
    m_rootLayout->setSpacing(8);

    m_pathRow = new QHBoxLayout();
    m_pathEdit = new QLineEdit(this);
    m_pathEdit->setPlaceholderText(QStringLiteral("Путь к текстовому файлу (>10 МБ)"));
    m_browseBtn = new QPushButton(QStringLiteral("Обзор..."), this);
    m_genBtn = new QPushButton(QStringLiteral("Создать тестовый файл (~13 МБ)"), this);
    m_pathRow->addWidget(m_pathEdit, 1);
    m_pathRow->addWidget(m_browseBtn);
    m_pathRow->addWidget(m_genBtn);
    m_rootLayout->addLayout(m_pathRow);

    m_btnRow = new QHBoxLayout();
    m_startBtn = new QPushButton(QStringLiteral("Старт"), this);
    m_cancelBtn = new QPushButton(QStringLiteral("Отмена"), this);
    m_snapshotBtn = new QPushButton(QStringLiteral("Снимок топ-слов (QMutex)"), this);
    m_btnRow->addWidget(m_startBtn);
    m_btnRow->addWidget(m_cancelBtn);
    m_btnRow->addWidget(m_snapshotBtn);
    m_btnRow->addStretch();
    m_rootLayout->addLayout(m_btnRow);

    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_rootLayout->addWidget(m_progress);

    m_probeEdit = new QLineEdit(this);
    m_probeEdit->setPlaceholderText(
        QStringLiteral("Печатайте здесь во время парсинга — интерфейс не замерзает"));
    m_rootLayout->addWidget(m_probeEdit);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_rootLayout->addWidget(m_status);

    m_result = new QPlainTextEdit(this);
    m_result->setReadOnly(true);
    m_result->setPlaceholderText(QStringLiteral("Топ слов появится здесь"));
    m_rootLayout->addWidget(m_result, 1);

    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setMaximumHeight(140);
    m_rootLayout->addWidget(m_log);

    connect(m_browseBtn,   &QPushButton::clicked, this, &MainWindow::browseFile);
    connect(m_genBtn,      &QPushButton::clicked, this, &MainWindow::generateSample);
    connect(m_startBtn,    &QPushButton::clicked, this, &MainWindow::startTask);
    connect(m_cancelBtn,   &QPushButton::clicked, this, &MainWindow::cancelTask);
    connect(m_snapshotBtn, &QPushButton::clicked, this, &MainWindow::showSnapshot);
}

void MainWindow::setupThread()
{
    m_thread = new QThread(this);          // QThread-объект живёт в GUI-потоке
    m_parser = new FileParser();           // БЕЗ родителя — иначе moveToThread запрещён
    m_parser->moveToThread(m_thread);

    // Запуск задачи — сигналом в рабочий поток (queued).
    connect(this, &MainWindow::startParsing,
            m_parser, &FileParser::parse);

    // Прогресс/результаты — обратно в GUI (auto → queued, т.к. потоки разные).
    connect(m_parser, &FileParser::progressChanged, this, &MainWindow::onProgress);
    connect(m_parser, &FileParser::finished,        this, &MainWindow::onFinished);
    connect(m_parser, &FileParser::errorOccurred,   this, &MainWindow::onError);
    connect(m_parser, &FileParser::cancelled,       this, &MainWindow::onCancelled);

    // Удаление worker'а — по завершении потока (в его же потоке).
    connect(m_thread, &QThread::finished, m_parser, &QObject::deleteLater);

    m_thread->start();                     // запускаем цикл событий рабочего потока
    log(QStringLiteral("[GUI] Рабочий поток запущен"));
}

void MainWindow::shutdownThread()
{
    if (!m_thread)
        return;
    if (m_parser)
        m_parser->cancel();        // 1. потокобезопасная просьба остановиться
    m_thread->quit();              // 2. цикл событий рабочего потока — завершиться
    if (!m_thread->wait(3000)) {   // 3. дождаться реального завершения
        qWarning() << "[GUI] поток не завершился за 3с — terminate()";
        m_thread->terminate();
        m_thread->wait();
    }
    // 4. worker удалится через deleteLater по finished()
    delete m_thread;
    m_thread = nullptr;
    m_parser = nullptr;            // QPointer обнулится сам, но подстрахуемся
    log(QStringLiteral("[GUI] Рабочий поток остановлен"));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    shutdownThread();
    QWidget::closeEvent(event);
}

void MainWindow::setBusy(bool busy)
{
    m_running = busy;
    m_startBtn->setEnabled(!busy);
    m_cancelBtn->setEnabled(busy);
    m_snapshotBtn->setEnabled(busy);
    m_browseBtn->setEnabled(!busy);
    m_genBtn->setEnabled(!busy);
    if (!busy)
        m_progress->setValue(0);
}

void MainWindow::log(const QString &line)
{
    m_log->appendPlainText(line);
    qDebug().noquote() << line;
}

void MainWindow::showTop(const QList<QPair<QString, int>> &top, const QString &title)
{
    QString text = title + QLatin1Char('\n');
    int place = 1;
    for (const auto &p : top) {
        text += QStringLiteral("%1. %2 — %3\n").arg(place++).arg(p.first).arg(p.second);
    }
    m_result->setPlainText(text);
}

// ---------- Слоты ----------

void MainWindow::browseFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Выберите текстовый файл"), QString(),
        QStringLiteral("Текстовые файлы (*.txt *.log);;Все файлы (*.*)"));
    if (!path.isEmpty())
        m_pathEdit->setText(path);
}

void MainWindow::generateSample()
{
    // Третий подход: QtConcurrent::run() + QFutureWatcher.
    m_genBtn->setEnabled(false);
    m_status->setText(QStringLiteral("Генерация тестового файла (~13 МБ)…"));

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    const QString path = QDir(dir).filePath(QStringLiteral("fileparser_sample.txt"));

    auto future = QtConcurrent::run([path]() -> QString {
        static const QStringList words = {
            "qt", "thread", "parser", "file", "mutex", "signal", "slot",
            "event", "loop", "worker", "progress", "cancel", "gui",
            "data", "buffer", "line", "word", "hash", "queue", "async",
            "поток", "файл", "парсер", "событие", "сигнал", "слот", "данные"
        };
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return QString();
        QTextStream ts(&f);
        qint64 written = 0;
        const qint64 target = 13LL * 1024 * 1024;   // ~13 МБ
        quint32 seed = 0x12345678u;
        while (written < target) {
            QString line;
            const int n = 8 + int(seed % 12);
            for (int i = 0; i < n; ++i) {
                seed = seed * 1664525u + 1013904223u;
                line += words.at(int(seed % words.size()));
                line += QLatin1Char(' ');
            }
            line += QLatin1Char('\n');
            ts << line;
            written += line.toUtf8().size();
        }
        return path;
    });

    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        const QString result = watcher->result();
        watcher->deleteLater();
        m_genBtn->setEnabled(true);
        if (result.isEmpty()) {
            m_status->setText(QStringLiteral("Не удалось создать файл"));
            return;
        }
        m_pathEdit->setText(result);
        m_status->setText(QStringLiteral("Тестовый файл создан: %1").arg(result));
        log(QStringLiteral("[GUI] QtConcurrent::run создал файл: %1").arg(result));
    });
    watcher->setFuture(future);
}

void MainWindow::startTask()
{
    if (m_running)
        return;
    const QString path = m_pathEdit->text().trimmed();
    if (path.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Внимание"),
                             QStringLiteral("Сначала укажите путь к файлу."));
        return;
    }
    setBusy(true);
    m_status->setText(QStringLiteral("Парсинг: %1").arg(path));
    log(QStringLiteral("[GUI] emit startParsing → рабочий поток"));
    emit startParsing(path);       // межпоточный вызов parse()
}

void MainWindow::cancelTask()
{
    if (!m_parser)
        return;
    log(QStringLiteral("[GUI] cancel() — потокобезопасный прямой вызов"));
    m_parser->cancel();            // исключение из правила: трогает только данные под мьютексом
    m_status->setText(QStringLiteral("Запрошена отмена…"));
}

void MainWindow::showSnapshot()
{
    if (!m_parser) {
        m_result->setPlainText(QStringLiteral("Парсер не создан."));
        return;
    }
    const auto top = m_parser->topWords(20);
    showTop(top, QStringLiteral("Снимок топ-20 (потокобезопасно, под QMutex):"));
    log(QStringLiteral("[GUI] снимок топ-слов (%1 записей)").arg(top.size()));
}

void MainWindow::onProgress(int percent)
{
    m_progress->setValue(percent);
}

void MainWindow::onFinished(int totalWords, int uniqueWords, qint64 elapsedMs)
{
    setBusy(false);
    m_progress->setValue(100);
    m_status->setText(QStringLiteral("Готово: слов %1, уникальных %2, %3 мс")
                          .arg(totalWords).arg(uniqueWords).arg(elapsedMs));
    const auto top = m_parser ? m_parser->topWords(20)
                              : QList<QPair<QString, int>>();
    showTop(top, QStringLiteral("Итог: топ-20 слов"));
    log(QStringLiteral("[GUI] finished: %1 слов, %2 уникальных, %3 мс")
            .arg(totalWords).arg(uniqueWords).arg(elapsedMs));
}

void MainWindow::onError(const QString &message)
{
    setBusy(false);
    m_status->setText(QStringLiteral("Ошибка: %1").arg(message));
    QMessageBox::critical(this, QStringLiteral("Ошибка"), message);
    log(QStringLiteral("[GUI] error: %1").arg(message));
}

void MainWindow::onCancelled()
{
    setBusy(false);
    m_status->setText(QStringLiteral("Парсинг отменён"));
    log(QStringLiteral("[GUI] cancelled"));
}