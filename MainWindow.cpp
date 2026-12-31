#include "MainWindow.h"
#include "DspWorker.h"
#include "BinaryStructures.h"
#include "ParlioDiscovery.h"

#include <QTreeView>
#include <QFileSystemModel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QComboBox>
#include <QPushButton>
#include <QLabel>
#include <QProgressBar>
#include <QThread>
#include <QHeaderView>
#include <QCheckBox>
#include <QTimer>
#include <QMessageBox>
#include <QCloseEvent>
#include <QFileInfo>
#include <QSettings>
#include <QStatusBar>
#include <fstream>
#include <memory>

MainWindow::MainWindow() {
    QWidget *central = new QWidget();
    QHBoxLayout *mainLayout = new QHBoxLayout(central);
    
    fileModel = new QFileSystemModel(this);
    fileModel->setRootPath("");
    fileModel->setNameFilters(QStringList() << "*.wav");
    fileModel->setNameFilterDisables(false);

    treeView = new QTreeView();
    treeView->setModel(fileModel);
    treeView->setColumnHidden(1, true); 
    treeView->setColumnHidden(2, true); 
    treeView->setColumnHidden(3, true);
    mainLayout->addWidget(treeView, 1);

    QVBoxLayout *rightLayout = new QVBoxLayout();
    infoBox = new QLabel("choose COHIRADIA WAV file...");
    infoBox->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    infoBox->setMinimumHeight(80);
    rightLayout->addWidget(new QLabel("<b>Fileinfo:</b>"));
    rightLayout->addWidget(infoBox);

    settingsContainer = new QWidget();
    QFormLayout *settingsForm = new QFormLayout(settingsContainer);

    editIP = new QLineEdit("127.0.0.1");
    editPort = new QLineEdit("1234");

    comboRate = new QComboBox();
    comboRate->addItem("5 MSPS (SMISDR, parlioSDR)", 5000000.0f);
    comboRate->addItem("10.0 MSPS (fl2k, parlioSDR)", 10000000.0f);
    comboRate->addItem("12.5 MSPS (SMISDR)", 12500000.0f);
    comboRate->addItem("15.625 MSPS (SMISDR)", 15625000.0f);
    comboRate->addItem("25 MSPS (SMISDR)", 25000000.0f);
    
    editShift = new QLineEdit("0");
    
    comboBits = new QComboBox();
    comboBits->addItem("8 Bit (Native)", 8);
    comboBits->addItem("8 Bit (in 16 Bit)", 816);
    comboBits->addItem("10 Bit", 10);
    comboBits->addItem("12 Bit", 12);
    comboBits->addItem("14 Bit", 14);
    comboBits->addItem("16 Bit", 16);
    comboBits->setCurrentIndex(2);

    checkAGC = new QCheckBox("AGC Aktiv");
    checkAGC->setChecked(true);
    editManualGain = new QLineEdit("65");
    editManualGain->setEnabled(false);
    connect(checkAGC, &QCheckBox::toggled, editManualGain, &QLineEdit::setDisabled);

    btnSearch = new QPushButton("Suchen");
    btnSearch->setToolTip("parlioSDR per mDNS im Netzwerk suchen; die erste gefundene Adresse wird eingetragen");
    QHBoxLayout *ipLayout = new QHBoxLayout();
    ipLayout->addWidget(editIP, 1);
    ipLayout->addWidget(btnSearch);
    settingsForm->addRow("IP:", ipLayout);
    settingsForm->addRow("Port:", editPort);
    settingsForm->addRow("Samplerate:", comboRate);
    settingsForm->addRow("Shift (Hz):", editShift);
    settingsForm->addRow("DAC Bits:", comboBits);
    
    QHBoxLayout *agcLayout = new QHBoxLayout();
    agcLayout->addWidget(checkAGC);
    agcLayout->addWidget(new QLabel("Gain %:"));
    agcLayout->addWidget(editManualGain);
    settingsForm->addRow("Amp:", agcLayout);

    checkOffset = new QCheckBox("DC Offset");
    checkOffset->setChecked(true); //  default on smi/parlio: on
    checkOffset->setToolTip("Offset binary for DACs with unsigned input: adds 2^(bits-1) to the samples "
                            "(128 at 8 bit, 512 / 2048 / 8192 at 10 / 12 / 14 bit, 32768 at 16 bit). "
                            "Applies to all DAC widths of the engines that send finished RF samples; "
                            "the I/Q mode is not affected (the DUC applies width and offset).");
    settingsForm->addRow("Options:", checkOffset);

    checkDSP32 = new QCheckBox("use INT32-DSP instead liquiddsp [for slower CPUs]");
    checkDSP32->setChecked(false); //  default off
    settingsForm->addRow("DSP-Machine:",checkDSP32);

    //Checkbox für das FPGA In-Band Signaling
    checkIQEngine = new QCheckBox("SW or FPGA DUC (16 Bit with In-Band Signaling)");
    checkIQEngine->setChecked(false); //  default off
    settingsForm->addRow("I/Q Mode:", checkIQEngine);

    // Welcher DUC mischt im I/Q Mode hoch? (parlioSDR schaltet dafuer ueber Port 5000 selbst
    // zwischen "mode duc" und "mode raw" um; smiSDR kennt nur den FPGA)
    comboDuc = new QComboBox();
    comboDuc->addItem("auto (ESP32 soft DUC if available, else FPGA)", static_cast<int>(parlio::DucChoice::Auto));
    comboDuc->addItem("ESP32 soft DUC (parlioSDR, mode duc)", static_cast<int>(parlio::DucChoice::Soft));
    comboDuc->addItem("FPGA (in-band signalling passed on, mode raw)", static_cast<int>(parlio::DucChoice::Fpga));
    comboDuc->setEnabled(false);               // nur mit I/Q Mode
    settingsForm->addRow("DUC:", comboDuc);
    
    rightLayout->addWidget(settingsContainer);

    statusLabel = new QLabel("Bandwidth Check");
    statusLabel->setWordWrap(true);
    statusLabel->setAlignment(Qt::AlignCenter);
    statusLabel->setStyleSheet("font-weight: bold; padding: 5px; border: 1px solid gray;");

    rightLayout->addWidget(new QLabel("<b>Network Compatibility:</b>"));
    rightLayout->addWidget(statusLabel);

    levelBar = new QProgressBar();
    levelBar->setRange(0, 100);
    levelBar->setTextVisible(false);
    levelBar->setFixedHeight(15);
    rightLayout->addWidget(new QLabel("<b>AGC Level:</b>"));
    rightLayout->addWidget(levelBar);

    progress = new QProgressBar();
    rightLayout->addWidget(new QLabel("<b>File progress:</b>"));
    rightLayout->addWidget(progress);

    QHBoxLayout *btnLayout = new QHBoxLayout();
    btnPlay = new QPushButton("PLAY"); btnStop = new QPushButton("STOP");
    btnStop->setEnabled(false);
    btnLayout->addWidget(btnPlay); btnLayout->addWidget(btnStop);
    rightLayout->addLayout(btnLayout);

    mainLayout->addLayout(rightLayout, 1);
    setCentralWidget(central);
    resize(950, 550);
    
    // Wenn die INT32-Engine gewählt wird, darf In-Band Signaling nicht aktiv sein
    connect(checkDSP32, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked) {
            checkIQEngine->setChecked(false);
        }
        updateInfrastrukturCheck();
    });

    // Wenn die FPGA In-Band Engine gewählt wird, deaktivieren wir die INT32-Engine
    // Zudem grauen wir Samplerate und Bits aus, da diese nativ aus der Datei bestimmt werden!
    connect(checkIQEngine, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked) {
            checkDSP32->setChecked(false);
            comboRate->setEnabled(false);
            comboBits->setEnabled(false);
        } else {
            comboRate->setEnabled(true);
            comboBits->setEnabled(true);
        }
        comboDuc->setEnabled(checked);
        updateInfrastrukturCheck();
    });


    connect(treeView, &QTreeView::clicked, this, &MainWindow::onFileSelected);
    connect(btnPlay, &QPushButton::clicked, this, &MainWindow::startStreaming);
    connect(btnStop, &QPushButton::clicked, this, &MainWindow::stopStreaming);
    connect(btnSearch, &QPushButton::clicked, this, &MainWindow::searchParlio);

    connect(checkAGC, &QCheckBox::toggled, this, &MainWindow::onAgcToggled);
    connect(editManualGain, &QLineEdit::textChanged, this, &MainWindow::onGainChanged);

    connect(checkOffset, &QCheckBox::toggled, this, &MainWindow::onOffsetToggled);
 
    connect(comboRate, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::updateInfrastrukturCheck);
    connect(comboBits, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::updateInfrastrukturCheck);
    updateInfrastrukturCheck();

    // NEU: Telemetrie-Timer fuer Fortschritts-/Pegelanzeige. Wird HIER mit
    // Parent "this" (MainWindow) erzeugt - lebt also garantiert im
    // GUI-Thread und bleibt dort auch, weil er niemals moveToThread()
    // durchlaeuft (nur der DspWorker wird verschoben, nicht MainWindow).
    // 50ms = 20Hz Update-Rate, unabhaengig vom Timing der DSP-Schleife.
    telemetryTimer = new QTimer(this);
    connect(telemetryTimer, &QTimer::timeout, this, &MainWindow::pollWorkerTelemetry);
    telemetryTimer->start(50);

    loadSettings();   // erst hier: alle Verbindungen stehen, abhaengige Felder werden nachgefuehrt
}

MainWindow::~MainWindow() {
    if (searchThread) searchThread->wait();   // dauert hoechstens wenige Sekunden
}

void MainWindow::closeEvent(QCloseEvent *event) {
    saveSettings();
    QMainWindow::closeEvent(event);
}

void MainWindow::searchParlio() {
    if (searchThread || currentWorker) return;
    btnSearch->setEnabled(false);
    btnSearch->setText("Suche...");
    editIP->setEnabled(false);
    btnPlay->setEnabled(false);    // nicht mit der alten Adresse starten

    // Die Suche blockiert ca. 2 s, deshalb in einem eigenen Thread
    struct Result { bool found = false; std::string ip, name; };
    auto result = std::make_shared<Result>();
    searchThread = QThread::create([result]() {
        result->found = parlio::find_first(result->ip, result->name);
    });
    connect(searchThread, &QThread::finished, this, [this, result]() {
        searchThread->deleteLater();
        searchThread = nullptr;
        btnSearch->setText("Suchen");
        btnSearch->setEnabled(true);
        editIP->setEnabled(true);
        btnPlay->setEnabled(true);
        if (result->found) {
            editIP->setText(QString::fromStdString(result->ip));
            statusBar()->showMessage(QString("parlioSDR gefunden: %1 (%2)")
                                     .arg(QString::fromStdString(result->name),
                                          QString::fromStdString(result->ip)), 8000);
        } else {
            statusBar()->showMessage("Kein parlioSDR gefunden (gleiches Netzsegment? UDP-Port 5353 frei?)", 8000);
        }
    });
    searchThread->start();
}

namespace {
// Combobox-Eintrag ueber seinen Datenwert waehlen (unabhaengig von Reihenfolge und Beschriftung)
void selectData(QComboBox *box, double value) {
    for (int i = 0; i < box->count(); ++i) {
        if (box->itemData(i).toDouble() == value) { box->setCurrentIndex(i); return; }
    }
}
QSettings appSettings() {
    // Linux: ~/.config/COHIRADIAStreamer/COHIRADIAStreamer.ini
    return QSettings(QSettings::IniFormat, QSettings::UserScope, "COHIRADIAStreamer", "COHIRADIAStreamer");
}
}

void MainWindow::saveSettings() const {
    QSettings s = appSettings();
    s.setValue("ip", editIP->text());
    s.setValue("port", editPort->text());
    s.setValue("samplerate", comboRate->currentData().toDouble());
    s.setValue("shift", editShift->text());
    s.setValue("dacBits", comboBits->currentData().toInt());
    s.setValue("agc", checkAGC->isChecked());
    s.setValue("gain", editManualGain->text());
    s.setValue("dcOffset", checkOffset->isChecked());
    s.setValue("dsp32", checkDSP32->isChecked());
    s.setValue("iqMode", checkIQEngine->isChecked());
    s.setValue("duc", comboDuc->currentData().toInt());
    s.setValue("file", selectedFile);
    s.setValue("geometry", saveGeometry());
}

void MainWindow::loadSettings() {
    QSettings s = appSettings();
    // Fehlt ein Eintrag (erster Start), bleibt der Vorgabewert der Oberflaeche stehen
    editIP->setText(s.value("ip", editIP->text()).toString());
    editPort->setText(s.value("port", editPort->text()).toString());
    selectData(comboRate, s.value("samplerate", comboRate->currentData()).toDouble());
    selectData(comboBits, s.value("dacBits", comboBits->currentData()).toInt());
    selectData(comboDuc, s.value("duc", comboDuc->currentData()).toInt());
    checkAGC->setChecked(s.value("agc", checkAGC->isChecked()).toBool());
    editManualGain->setText(s.value("gain", editManualGain->text()).toString());
    checkOffset->setChecked(s.value("dcOffset", checkOffset->isChecked()).toBool());
    checkDSP32->setChecked(s.value("dsp32", checkDSP32->isChecked()).toBool());
    checkIQEngine->setChecked(s.value("iqMode", checkIQEngine->isChecked()).toBool());

    const QString file = s.value("file").toString();
    if (!file.isEmpty() && QFileInfo::exists(file)) {
        loadFile(file);
        const QModelIndex index = fileModel->index(file);
        treeView->setCurrentIndex(index);
        treeView->scrollTo(index, QAbstractItemView::PositionAtCenter);
        // Das Dateisystemmodell laedt asynchron: kurz nachfuehren, bis die Ordner gelesen sind
        auto follow = connect(fileModel, &QFileSystemModel::directoryLoaded, this, [this, file]() {
            treeView->scrollTo(fileModel->index(file), QAbstractItemView::PositionAtCenter);
        });
        QTimer::singleShot(3000, this, [follow]() { QObject::disconnect(follow); });
    }
    // nach loadFile(): ein von Hand geaenderter Shift hat Vorrang vor dem Wert aus dem Dateinamen
    editShift->setText(s.value("shift", editShift->text()).toString());

    restoreGeometry(s.value("geometry").toByteArray());
}

void MainWindow::pollWorkerTelemetry() {
    if (!currentWorker) return;
    progress->setValue((int)currentWorker->progressPct.load(std::memory_order_relaxed));
    updateLevelBar(currentWorker->levelPct.load(std::memory_order_relaxed));
}

void MainWindow::updateLevelBar(int val) {
    levelBar->setValue(val);
    if (val > 90) levelBar->setStyleSheet("QProgressBar::chunk { background-color: red; }");
    else if (val > 70) levelBar->setStyleSheet("QProgressBar::chunk { background-color: yellow; }");
    else levelBar->setStyleSheet("QProgressBar::chunk { background-color: #00FF00; }");
}

void MainWindow::updateInfrastrukturCheck() {
    float rate = comboRate->currentData().toFloat();
    QString rateText = comboRate->currentText();

    // Auch bei 10, 12, 14 Bit oder "8 in 16" wird ein 16-Bit Slot (2 Bytes) übertragen.
    // Nur im "echten" 8-Bit Modus (Native) wird tatsächlich nur 1 Byte übertragen.   
    int transmissionBits = 16; 
    int selectedBits = comboBits->currentData().toInt();
    
    if (selectedBits == 8) {
        transmissionBits = 8; // Nur hier halbiert sich die Rate auf dem Kabel
    }

        if (checkIQEngine && checkIQEngine->isChecked()) {
        rate = static_cast<float>(currentFileSampleRate);
        rate = 2*rate; //  I und Q zu je 16 Bit, also interleaved
        transmissionBits = 16; // In-Band Signaling läuft mit 16 Bit
    }

    // Berechnung: Samplerate * Bits pro Sample / 1 Million = MBit/s
    float mbit = (rate * transmissionBits) / 1000000.0f;

    auto getSpan = [](const QString& name, bool green, bool yellow) {
        QString color = "red";
        if (green) color = "#00FF00";
        else if (yellow) color = "yellow";
        return QString("<span style='color:%1;'>%2</span>").arg(color, name);
    };

    // Grenzwerte (angepasst an realen TCP/IP Overhead)
    QString eth = getSpan("Ethernet (100)", (mbit < 85), (mbit >= 85 && mbit < 96));
    QString usb = getSpan("USB2", (mbit < 280), (mbit >= 280 && mbit < 420));
    QString gbe = getSpan("Gigabit / USB3", (mbit < 850), (mbit >= 850 && mbit < 960));
    QString fib = getSpan("Fiber", true, false);

    statusLabel->setText(QString("%1  -  %2  -  %3  -  %4<br>"
                                 "<small>Required Throughput: <b>%5 MBit/s</b></small>")
                         .arg(eth, usb, gbe, fib).arg(mbit, 0, 'f', 1));
}


void MainWindow::onFileSelected(const QModelIndex &index) {
    if (btnStop->isEnabled()) return; // Während Play keine neue Datei wählen
    QString path = fileModel->filePath(index);
    if (!path.endsWith(".wav")) return;
    loadFile(path);
}

void MainWindow::loadFile(const QString &path) {
    std::ifstream file(path.toStdString(), std::ios::binary);
    RiffHeader riff; file.read((char*)&riff, sizeof(RiffHeader));
    uint32_t sRate = 0; QString nextFile = "Keine"; ChunkHeader chunk;
    while(file.read((char*)&chunk, sizeof(ChunkHeader))) {
        std::string tag(chunk.id, 4);
        if(tag == "fmt ") {
            FmtStruct fmt; file.read((char*)&fmt, sizeof(FmtStruct));
            sRate = fmt.sampleRate; file.seekg(chunk.size - sizeof(FmtStruct), std::ios::cur);
        } else if(tag == "auxi") {
            AuxiContent aux; file.read((char*)&aux, sizeof(AuxiContent));
            nextFile = QString::fromLatin1(aux.filename).trimmed();
            file.seekg(chunk.size - sizeof(AuxiContent), std::ios::cur);
        } else file.seekg(chunk.size, std::ios::cur);
    }

    currentFileSampleRate = sRate; //Samplerate für spätere Berechnungen in der Klasse merken
    float cf = 0;
    size_t khzPos = path.toStdString().find("kHz");
    if (khzPos != std::string::npos) {
        size_t start = path.toStdString().find_last_of("_ ", khzPos);
        start = (start == std::string::npos) ? 0 : start + 1;
        cf = std::stof(path.toStdString().substr(start, khzPos - start)) * 1000.0f;
    }
    infoBox->setText(QString("Rate: %1 Hz | Shift: %2 Hz\nNext: %3").arg(sRate).arg(cf).arg(nextFile));
    editShift->setText(QString::number(cf));
    selectedFile = path;
   
    updateInfrastrukturCheck();
}

void MainWindow::startStreaming() {
    if (selectedFile.isEmpty() || searchThread) return;
    saveSettings();   // auch dann gesichert, wenn das Programm spaeter abgebrochen wird
    btnSearch->setEnabled(false);
    
    // UI Sperren
    treeView->setEnabled(false);
    btnPlay->setEnabled(false);
    btnStop->setEnabled(true);
    editIP->setEnabled(false);
    editPort->setEnabled(false);
    comboRate->setEnabled(false);
    comboBits->setEnabled(false);
    editShift->setEnabled(false);
    checkDSP32->setEnabled(false);
    checkIQEngine->setEnabled(false);
    comboDuc->setEnabled(false);

    // AGC und Gain bleiben ENABLED!
    checkAGC->setEnabled(true); 
    editManualGain->setEnabled(true);

    QThread *thread = new QThread();
    DspWorker *worker = new DspWorker();

    // Parameter an den Worker übergeben
    worker->filePath = selectedFile;
    worker->targetIP = editIP->text();
    worker->targetPort = editPort->text().toInt();
    worker->targetBits = comboBits->currentData().toInt();
    worker->manualShiftFreq = editShift->text().toFloat();
    worker->useAGC = checkAGC->isChecked();
    worker->useOffset = checkOffset->isChecked();
    worker->checkDSP32 = checkDSP32->isChecked();
    worker->checkIQEngine = checkIQEngine->isChecked(); // NEU: Aktiviert run_IQ_engine
    worker->ducChoice = static_cast<parlio::DucChoice>(comboDuc->currentData().toInt());
    worker->manualGainValue = editManualGain->text().toFloat() / 100.0f;
    

    QString rateText = comboRate->currentText();
    worker->targetRate = comboRate->currentData().toFloat();

    // Worker in den Thread verschieben
    worker->moveToThread(thread);

    // Signal-Slot Verbindungen für Thread-Steuerung und Telemetrie
    connect(thread, &QThread::started, worker, &DspWorker::process);
    connect(worker, &DspWorker::finished, thread, &QThread::quit);
    connect(worker, &DspWorker::finished, worker, &DspWorker::deleteLater);
    connect(thread, &QThread::finished, thread, &QThread::deleteLater);

    // Meldung des Workers (z. B. Moduswechsel fehlgeschlagen); Kontext this -> Ausfuehrung im GUI-Thread
    connect(worker, &DspWorker::errorOccurred, this, [this](const QString &message) {
        QMessageBox::warning(this, "COHIRADIAStreamer", message);
    });

    // HINWEIS: Keine direkten progressUpdated/levelUpdated-Connections mehr.
    // Diese Werte werden jetzt per telemetryTimer (siehe Konstruktor und
    // pollWorkerTelemetry()) aus worker->progressPct/levelPct ausgelesen -
    // dadurch feuert der DSP-Thread nie mehr ein Cross-Thread-Signal im
    // Hot-Path.

    // Clean-Up beim Beenden des Streamings
    connect(worker, &DspWorker::finished, this, [this](){ 

       // UI wieder freigeben
       btnSearch->setEnabled(true);
       editIP->setEnabled(true);
       editPort->setEnabled(true);
       comboRate->setEnabled(true);
       comboBits->setEnabled(true);
       editShift->setEnabled(true);
       checkDSP32->setEnabled(true);
       checkIQEngine->setEnabled(true);
       comboDuc->setEnabled(checkIQEngine->isChecked());
       // Ausgegrauter Zustand der Comboboxen nach Stop wiederherstellen, 
       // falls In-Band Engine weiterhin selektiert ist
       if (checkIQEngine->isChecked()) {
          comboRate->setEnabled(false);
          comboBits->setEnabled(false);
       }

       // UI-Elemente
       treeView->setEnabled(true);
       btnPlay->setEnabled(true); 
       btnStop->setEnabled(false); 

       levelBar->setValue(0);
       progress->setValue(0); // Fortschrittsbalken auch zurücksetzen

       // WICHTIG: currentWorker zuruecksetzen, BEVOR worker->deleteLater()
       // greift (siehe connect(worker, &DspWorker::finished, worker,
       // &DspWorker::deleteLater) oben) - sonst koennte der telemetryTimer
       // (der alle 50ms unabhaengig weiterlaeuft) kurzzeitig auf einen
       // bereits zur Loeschung vorgemerkten Worker zugreifen.
       currentWorker = nullptr;
    });

    currentWorker = worker;
    thread->start();
}

void MainWindow::stopStreaming() { 
    if (currentWorker) {
        currentWorker->running = false; 
    }
}

void MainWindow::onOffsetToggled(bool checked) {
    if (currentWorker) {
        currentWorker->useOffset = checked;
        currentWorker->checkDSP32 = checked;
    }
}

void MainWindow::onAgcToggled(bool checked) {
     if (currentWorker) currentWorker->useAGC = checked;
}

void MainWindow::onGainChanged(const QString &text) {
     if (currentWorker) {
         float val = text.toFloat() / 100.0f;
         currentWorker->manualGainValue = qBound(0.0f, val, 1.0f);
     }
}
