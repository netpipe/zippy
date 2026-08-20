// Qt 5.12 single-file demo replacing basic functionality of
// https://github.com/wasdwasd0105/7zip-pyside/
// This example uses the 7-Zip CLI (7z / 7za) via QProcess.
// Build (example):
//   qmake && make
// Or with CMake, add Qt5::Widgets.
// Assumes `7z` is available in PATH.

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

class SevenZipDemo : public QWidget
{
    Q_OBJECT
public:
    SevenZipDemo(QWidget *parent = nullptr) : QWidget(parent)
    {
        setWindowTitle("7-Zip CLI Qt Demo (Qt 5.12)");
        resize(700, 500);

        auto *mainLayout = new QVBoxLayout(this);

        // Archive selection
        auto *archiveLayout = new QHBoxLayout;
        archiveEdit = new QLineEdit;
        auto *browseArchiveBtn = new QPushButton("Browse Archive");
        archiveLayout->addWidget(new QLabel("Archive:"));
        archiveLayout->addWidget(archiveEdit);
        archiveLayout->addWidget(browseArchiveBtn);

        // Output directory
        auto *outLayout = new QHBoxLayout;
        outDirEdit = new QLineEdit;
        auto *browseOutBtn = new QPushButton("Browse Output Dir");
        outLayout->addWidget(new QLabel("Output:"));
        outLayout->addWidget(outDirEdit);
        outLayout->addWidget(browseOutBtn);

        // Action buttons
        auto *btnLayout = new QHBoxLayout;
        auto *listBtn = new QPushButton("List");
        auto *extractBtn = new QPushButton("Extract");
        auto *addBtn = new QPushButton("Add Files");
        btnLayout->addWidget(listBtn);
        btnLayout->addWidget(extractBtn);
        btnLayout->addWidget(addBtn);

        // Log output
        logEdit = new QTextEdit;
        logEdit->setReadOnly(true);

        mainLayout->addLayout(archiveLayout);
        mainLayout->addLayout(outLayout);
        mainLayout->addLayout(btnLayout);
        mainLayout->addWidget(new QLabel("7-Zip Output:"));
        mainLayout->addWidget(logEdit);

        process = new QProcess(this);
        process->setProcessChannelMode(QProcess::MergedChannels);

        connect(browseArchiveBtn, &QPushButton::clicked, this, &SevenZipDemo::browseArchive);
        connect(browseOutBtn, &QPushButton::clicked, this, &SevenZipDemo::browseOutDir);
        connect(listBtn, &QPushButton::clicked, this, &SevenZipDemo::listArchive);
        connect(extractBtn, &QPushButton::clicked, this, &SevenZipDemo::extractArchive);
        connect(addBtn, &QPushButton::clicked, this, &SevenZipDemo::addFiles);

        connect(process, &QProcess::readyRead, this, &SevenZipDemo::readOutput);
        connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &SevenZipDemo::processFinished);
    }

private slots:
    void browseArchive()
    {
        QString file = QFileDialog::getOpenFileName(this, "Select Archive");
        if (!file.isEmpty())
            archiveEdit->setText(file);
    }

    void browseOutDir()
    {
        QString dir = QFileDialog::getExistingDirectory(this, "Select Output Directory");
        if (!dir.isEmpty())
            outDirEdit->setText(dir);
    }

    void listArchive()
    {
        if (!checkArchive()) return;
        run7z({"l", archiveEdit->text()});
    }

    void extractArchive()
    {
        if (!checkArchive()) return;
        if (outDirEdit->text().isEmpty())
        {
            QMessageBox::warning(this, "Missing Output", "Please select an output directory.");
            return;
        }
        run7z({"x", archiveEdit->text(), "-o" + outDirEdit->text(), "-y"});
    }

    void addFiles()
    {
        if (archiveEdit->text().isEmpty())
        {
            QMessageBox::warning(this, "Missing Archive", "Please specify an archive path.");
            return;
        }
        QStringList files = QFileDialog::getOpenFileNames(this, "Select Files to Add");
        if (files.isEmpty()) return;

        QStringList args;
        args << "a" << archiveEdit->text();
        args << files;
        run7z(args);
    }

    void readOutput()
    {
        logEdit->append(QString::fromLocal8Bit(process->readAll()));
    }

    void processFinished(int code, QProcess::ExitStatus status)
    {
        Q_UNUSED(status);
        logEdit->append(QString("\nProcess finished with exit code %1").arg(code));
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

    void run7z(const QStringList &args)
    {
        logEdit->clear();
        process->start(QApplication::applicationDirPath() + "/7z", args);
        if (!process->waitForStarted())
        {
            QMessageBox::critical(this, "Error", "Failed to start 7z. Is it in PATH?");
        }
    }

    QLineEdit *archiveEdit;
    QLineEdit *outDirEdit;
    QTextEdit *logEdit;
    QProcess *process;
};



int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    SevenZipDemo w;
    w.show();
    return app.exec();
}
#include "main.moc"
