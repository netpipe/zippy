#include <QApplication>
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLineEdit>
#include <QLabel>
#include <QTextEdit>
#include <QFileDialog>
#include <QProcess>
#include <QMessageBox>
#include <QListWidget>
#include <QFile>

class SevenZipDemo : public QWidget
{
    Q_OBJECT
public:
    SevenZipDemo(QWidget *parent = nullptr) : QWidget(parent)
    {
        setWindowTitle("7-Zip CLI Qt Demo");
        resize(700, 600);

        auto *mainLayout = new QVBoxLayout(this);

        auto *archiveLayout = new QHBoxLayout;
        archiveEdit = new QLineEdit;
        auto *browseArchiveBtn = new QPushButton("Browse Archive");
        archiveLayout->addWidget(new QLabel("Archive:"));
        archiveLayout->addWidget(archiveEdit);
        archiveLayout->addWidget(browseArchiveBtn);

        auto *outLayout = new QHBoxLayout;
        outDirEdit = new QLineEdit;
        auto *browseOutBtn = new QPushButton("Browse Output Dir");
        outLayout->addWidget(new QLabel("Output:"));
        outLayout->addWidget(outDirEdit);
        outLayout->addWidget(browseOutBtn);

        auto *passLayout = new QHBoxLayout;
        passwordEdit = new QLineEdit;
        passwordEdit->setEchoMode(QLineEdit::Password);
        passLayout->addWidget(new QLabel("Password:"));
        passLayout->addWidget(passwordEdit);

        auto *btnLayout = new QHBoxLayout;
        auto *extractBtn = new QPushButton("Extract");
        auto *addBtn = new QPushButton("Add Files");
        btnLayout->addStretch();
        btnLayout->addWidget(extractBtn);
        btnLayout->addWidget(addBtn);
        btnLayout->addStretch();

        auto *listControlLayout = new QHBoxLayout;
        auto *removeBtn = new QPushButton("Remove Selected");
        auto *refreshBtn = new QPushButton("Refresh List");
        listControlLayout->addStretch();
        listControlLayout->addWidget(removeBtn);
        listControlLayout->addWidget(refreshBtn);
        listControlLayout->addStretch();

        fileListWidget = new QListWidget;

        logEdit = new QTextEdit;
        logEdit->setReadOnly(true);
        logEdit->setMaximumHeight(150);

        mainLayout->addLayout(archiveLayout);
        mainLayout->addLayout(outLayout);
        mainLayout->addLayout(passLayout);
        mainLayout->addLayout(btnLayout);
        mainLayout->addWidget(new QLabel("Archive Contents:"));
        mainLayout->addWidget(fileListWidget);
        mainLayout->addLayout(listControlLayout);
        mainLayout->addWidget(new QLabel("7-Zip Output:"));
        mainLayout->addWidget(logEdit);

        connect(browseArchiveBtn, &QPushButton::clicked, this, &SevenZipDemo::browseArchive);
        connect(browseOutBtn, &QPushButton::clicked, this, &SevenZipDemo::browseOutDir);
        connect(extractBtn, &QPushButton::clicked, this, &SevenZipDemo::extractArchive);
        connect(addBtn, &QPushButton::clicked, this, &SevenZipDemo::addFiles);
        connect(removeBtn, &QPushButton::clicked, this, &SevenZipDemo::removeSelectedFile);
        connect(refreshBtn, &QPushButton::clicked, this, &SevenZipDemo::listContents);
        connect(archiveEdit, &QLineEdit::returnPressed, this, &SevenZipDemo::listContents);
        connect(passwordEdit, &QLineEdit::returnPressed, this, &SevenZipDemo::listContents);
    }

private slots:
    void browseArchive()
    {
        QString file = QFileDialog::getOpenFileName(this, "Select Archive");
        if (!file.isEmpty()) {
            archiveEdit->setText(file);
            listContents();
        }
    }

    void browseOutDir()
    {
        QString dir = QFileDialog::getExistingDirectory(this, "Select Output Directory");
        if (!dir.isEmpty())
            outDirEdit->setText(dir);
    }

    void listContents()
    {
        QString archivePath = archiveEdit->text();
        if (archivePath.isEmpty() || !QFile::exists(archivePath)) {
            fileListWidget->clear();
            return;
        }

        QStringList args;
        args << "l" << "-slt" << archivePath;

        QString password = passwordEdit->text();
        if (!password.isEmpty()) {
            args << QString("-p%1").arg(password);
        }

        QProcess *p = new QProcess(this);
        p->setProcessChannelMode(QProcess::MergedChannels);
        connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &SevenZipDemo::parseListOutput);

#ifdef Q_OS_WIN
        p->start("7z.exe", args);
#else
        p->start("7z", args);
#endif
        p->closeWriteChannel(); // Prevents 7z from hanging waiting for password input
    }

    void parseListOutput(int exitCode, QProcess::ExitStatus status)
    {
        Q_UNUSED(status);
        QProcess *p = qobject_cast<QProcess*>(sender());
        if (!p) return;

        QString output = QString::fromLocal8Bit(p->readAll());

        if (exitCode != 0) {
            if (output.contains("password", Qt::CaseInsensitive) ||
                output.contains("encrypted", Qt::CaseInsensitive) ||
                output.contains("Wrong password", Qt::CaseInsensitive)) {

                QMessageBox::warning(this, "Password Required",
                    "This archive requires a password to view its contents.\n\n"
                    "Enter the password above and press Enter, then try again.");
                fileListWidget->clear();
            } else {
                logEdit->append("List failed: " + output);
            }
            p->deleteLater();
            return;
        }

        fileListWidget->clear();
        QStringList lines = output.split('\n');
        bool firstPath = true;
        for (const QString &line : lines) {
            if (line.startsWith("Path = ")) {
                if (firstPath) {
                    firstPath = false;
                    continue;
                }
                QString fileName = line.mid(7).trimmed();
                if (fileName.endsWith('\r')) fileName.chop(1);
                if (!fileName.isEmpty()) {
                    fileListWidget->addItem(fileName);
                }
            }
        }

        if (fileListWidget->count() == 0) {
            logEdit->append("Archive is empty.");
        } else {
            logEdit->append("Listed " + QString::number(fileListWidget->count()) + " items.");
        }
        p->deleteLater();
    }

    void extractArchive()
    {
        if (!checkArchive()) return;
        if (outDirEdit->text().isEmpty())
        {
            QMessageBox::warning(this, "Missing Output", "Please select an output directory.");
            return;
        }
        QStringList args;
        args << "x" << archiveEdit->text() << "-o" + outDirEdit->text() << "-y";

        QString password = passwordEdit->text();
        if (!password.isEmpty()) {
            args << QString("-p%1").arg(password);
        }

        run7z(args, "extract");
    }

    void addFiles()
    {
        QString archivePath = archiveEdit->text();
        if (archivePath.isEmpty())
        {
            archivePath = QFileDialog::getSaveFileName(this, "Create New Archive", "",
                "7-Zip Archive (*.7z);;Zip Archive (*.zip);;All Files (*)");
            if (archivePath.isEmpty()) return;
            archiveEdit->setText(archivePath);
        }

        QStringList files = QFileDialog::getOpenFileNames(this, "Select Files to Add");
        if (files.isEmpty()) return;

        QStringList args;
        args << "a" << archivePath;

        QString password = passwordEdit->text();
        if (!password.isEmpty()) {
            args << QString("-p%1").arg(password);
            if (archivePath.endsWith(".7z", Qt::CaseInsensitive)) {
                args << "-mhe=on";
            }
        }

        args << files;
        run7z(args, "add");
    }

    void removeSelectedFile()
    {
        QListWidgetItem *item = fileListWidget->currentItem();
        if (!item) {
            QMessageBox::information(this, "Remove", "Please select a file to remove.");
            return;
        }

        QString archivePath = archiveEdit->text();
        if (archivePath.isEmpty()) return;

        QString fileToRemove = item->text();

        if (QMessageBox::question(this, "Confirm",
            "Remove '" + fileToRemove + "' from archive?") != QMessageBox::Yes)
            return;

        QStringList args;
        args << "d" << archivePath << fileToRemove;
        QString password = passwordEdit->text();
        if (!password.isEmpty()) {
            args << QString("-p%1").arg(password);
        }

        run7z(args, "delete");
    }

    void run7z(const QStringList &args, const QString &actionType)
    {
        logEdit->append("\n--- Running 7z " + actionType + " ---");
        QProcess *p = new QProcess(this);
        p->setProcessChannelMode(QProcess::MergedChannels);

        if (actionType == "add") {
            connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                    this, &SevenZipDemo::onFilesAdded);
        } else if (actionType == "delete") {
            connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                    this, &SevenZipDemo::onFileRemoved);
        } else if (actionType == "extract") {
            connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                    this, &SevenZipDemo::onExtractFinished);
        }

#ifdef Q_OS_WIN
        p->start("7z.exe", args);
#else
        p->start("7z", args);
#endif
        p->closeWriteChannel(); // Prevents 7z from hanging waiting for input

        if (!p->waitForStarted())
        {
            QMessageBox::critical(this, "Error", "Failed to start 7z. Is it in PATH?");
            p->deleteLater();
        }
    }

    void onFilesAdded(int exitCode, QProcess::ExitStatus status)
    {
        Q_UNUSED(status);
        QProcess *p = qobject_cast<QProcess*>(sender());
        if (!p) return;

        logEdit->append(QString::fromLocal8Bit(p->readAll()));
        if (exitCode == 0) {
            logEdit->append("Files added successfully. Refreshing list...");
            listContents();
        } else {
            logEdit->append("Failed to add files.");
        }
        p->deleteLater();
    }

    void onFileRemoved(int exitCode, QProcess::ExitStatus status)
    {
        Q_UNUSED(status);
        QProcess *p = qobject_cast<QProcess*>(sender());
        if (!p) return;

        logEdit->append(QString::fromLocal8Bit(p->readAll()));
        if (exitCode == 0) {
            logEdit->append("File removed. Refreshing list...");
            listContents();
        } else {
            logEdit->append("Failed to remove file.");
        }
        p->deleteLater();
    }

    void onExtractFinished(int exitCode, QProcess::ExitStatus status)
    {
        Q_UNUSED(status);
        QProcess *p = qobject_cast<QProcess*>(sender());
        if (!p) return;

        QString output = QString::fromLocal8Bit(p->readAll());
        logEdit->append(output);
        if (exitCode == 0) {
            logEdit->append("Extraction completed successfully.");
        } else if (output.contains("password", Qt::CaseInsensitive) ||
                   output.contains("Wrong password", Qt::CaseInsensitive)) {
            QMessageBox::warning(this, "Wrong Password",
                "Extraction failed. The password is missing or incorrect.");
        } else {
            logEdit->append("Extraction failed.");
        }
        p->deleteLater();
    }

private:
    bool checkArchive()
    {
        if (archiveEdit->text().isEmpty())
        {
            QMessageBox::warning(this, "Missing Archive", "Please select an archive file.");
            return false;
        }
        return true;
    }

    QLineEdit *archiveEdit;
    QLineEdit *outDirEdit;
    QLineEdit *passwordEdit;
    QTextEdit *logEdit;
    QListWidget *fileListWidget;
};

#include "main.moc"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    SevenZipDemo w;
    w.show();
    return app.exec();
}
