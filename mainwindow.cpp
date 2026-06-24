#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPluginLoader>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSet>
#include <QSpinBox>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextStream>
#include <QToolBar>
#include <QVBoxLayout>
#include <QRegularExpression>

namespace
{
    const char *kDbConnectionName = "annotation_training_connection";
    const char *kMySqlHost = "127.0.0.1";
    const int kMySqlPort = 3306;
    const char *kMySqlUser = "root";
    const char *kMySqlPassword = "123456";
    const char *kMySqlDatabase = "qt_results";

        // 去除 Python/控制台输出中的 ANSI 控制序列。
QString stripAnsiSequences(const QString &text)
    {
        static const QRegularExpression ansiPattern(QStringLiteral("\\x1B\\[[0-9;]*[A-Za-z]"));
        QString cleaned = text;
        cleaned.remove(ansiPattern);
        cleaned.remove(QRegularExpression(QStringLiteral("\\x1B\\][^\\x07]*\\x07")));
        return cleaned;
    }

        // 将存在的目录追加到 PATH 前部，避免重复添加。
void prependToPathIfNeeded(const QString &dirPath)
    {
        if (dirPath.isEmpty())
        {
            return;
        }
        const QDir dir(dirPath);
        if (!dir.exists())
        {
            return;
        }

        const QString normalized = QDir::toNativeSeparators(dir.absolutePath());
        const QString currentPath = qEnvironmentVariable("PATH");
        const QStringList entries = currentPath.split(';', Qt::SkipEmptyParts);
        for (const QString &entry : entries)
        {
            if (QDir::toNativeSeparators(entry).compare(normalized, Qt::CaseInsensitive) == 0)
            {
                return;
            }
        }
        qputenv("PATH", QString("%1;%2").arg(normalized, currentPath).toLocal8Bit());
    }

        // 将常见 MySQL/Qt 运行库目录加入 PATH 搜索范围。
void ensureMySqlRuntimePathHints()
    {
        const QString appDir = QCoreApplication::applicationDirPath();
        prependToPathIfNeeded(appDir);

        const QString mysqlExe = QStandardPaths::findExecutable("mysql");
        if (!mysqlExe.isEmpty())
        {
            prependToPathIfNeeded(QFileInfo(mysqlExe).absolutePath());
        }

        static const QStringList commonDirs = {
            QStringLiteral("C:/Program Files/MySQL/MySQL Server 8.0/bin"),
            QStringLiteral("C:/Program Files/MySQL/MySQL Server 8.0/lib"),
            QStringLiteral("C:/Program Files/MySQL/MySQL Server 8.4/bin"),
            QStringLiteral("C:/Program Files/MySQL/MySQL Server 8.4/lib"),
            QStringLiteral("C:/Program Files/MySQL/MySQL Server 9.0/bin"),
            QStringLiteral("C:/Program Files/MySQL/MySQL Server 9.0/lib"),
            QStringLiteral("C:/ProgramData/MySQL/MySQL Server 8.0/bin"),
            QStringLiteral("C:/ProgramData/MySQL/MySQL Server 8.0/lib"),
            QStringLiteral("C:/ProgramData/MySQL/MySQL Server 8.4/bin"),
            QStringLiteral("C:/ProgramData/MySQL/MySQL Server 8.4/lib"),
            QStringLiteral("D:/Anaconda3/Library/bin")};
        for (const QString &dir : commonDirs)
        {
            prependToPathIfNeeded(dir);
        }
    }

        // 判断数据库错误是否属于驱动加载失败。
bool isDriverLoadFailure(const QString &text)
    {
        const QString lower = text.toLower();
        return lower.contains("driver not loaded") || lower.contains("not loaded") || lower.contains("unable to load");
    }

        // 从训练日志中提取关键指标并生成紧凑记录文本。
QString buildCompactTrainResult(
        const QPlainTextEdit *trainingLogEdit,
        const QString &status,
        const QString &message,
        const QString &modelPath)
    {
        QString baseInfo = QString("status=%1 | message=%2 | model=%3")
            .arg(status, message, modelPath);

        if (trainingLogEdit == nullptr)
        {
            return baseInfo + " | summary=not_found";
        }

        QString precisionLine, recallLine, map50Line, map5095Line;
        const QStringList lines = trainingLogEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
        for (const QString &rawLine : lines)
        {
            const QString line = rawLine.trimmed();
            if (line.contains("summary/precision=")) precisionLine = line;
            else if (line.contains("summary/recall=")) recallLine = line;
            else if (line.contains("summary/mAP50-95=")) map5095Line = line;
            else if (line.contains("summary/mAP50=")) map50Line = line;
        }

        QStringList metricLines;
        if (!precisionLine.isEmpty()) metricLines << precisionLine;
        if (!recallLine.isEmpty()) metricLines << recallLine;
        if (!map50Line.isEmpty()) metricLines << map50Line;
        if (!map5095Line.isEmpty()) metricLines << map5095Line;

        QString result = baseInfo;
        if (!metricLines.isEmpty())
        {
            result += "\n" + metricLines.join("\n");
        }
        else
        {
            result += " | summary=not_found";
        }
        return result;
    }
        // 在程序目录和 PATH 中查找指定文件。
bool fileExistsInAppOrPath(const QString &fileName)
    {
        if (fileName.isEmpty())
        {
            return false;
        }
        const QString appPath = QDir(QCoreApplication::applicationDirPath()).filePath(fileName);
        if (QFileInfo::exists(appPath))
        {
            return true;
        }

        const QStringList pathEntries = qEnvironmentVariable("PATH").split(';', Qt::SkipEmptyParts);
        for (const QString &entry : pathEntries)
        {
            const QString candidate = QDir(entry).filePath(fileName);
            if (QFileInfo::exists(candidate))
            {
                return true;
            }
        }
        return false;
    }

        // 检查 MySQL Qt 驱动常见依赖 DLL 是否缺失。
QStringList detectLikelyMissingMySqlRuntimeDlls()
    {
        const QStringList requiredDlls = {
            QStringLiteral("libmysql.dll"),
            QStringLiteral("libssl-1_1-x64.dll"),
            QStringLiteral("libcrypto-1_1-x64.dll"),
            QStringLiteral("VCRUNTIME140.dll"),
            QStringLiteral("VCRUNTIME140_1.dll"),
            QStringLiteral("MSVCP140.dll")};

        QStringList missing;
        for (const QString &dll : requiredDlls)
        {
            if (!fileExistsInAppOrPath(dll))
            {
                missing << dll;
            }
        }
        return missing;
    }

        // 收集 qsqlmysql 插件加载诊断信息。
QStringList collectQMySqlPluginDiagnostics()
    {
        QStringList lines;
        const QStringList pluginNames = {
            QStringLiteral("qsqlmysql.dll"),
            QStringLiteral("qsqlmysqld.dll")};

        const QStringList libraryPaths = QCoreApplication::libraryPaths();
        for (const QString &basePath : libraryPaths)
        {
            for (const QString &pluginName : pluginNames)
            {
                const QString pluginPath = QDir(basePath).filePath(QStringLiteral("sqldrivers/%1").arg(pluginName));
                if (!QFileInfo::exists(pluginPath))
                {
                    continue;
                }

                QPluginLoader loader(pluginPath);
                if (loader.load())
                {
                    lines << QStringLiteral("[db] qsqlmysql plugin load success: %1").arg(QDir::toNativeSeparators(pluginPath));
                    loader.unload();
                }
                else
                {
                    lines << QStringLiteral("[db] qsqlmysql plugin load failed: %1 | %2")
                                 .arg(QDir::toNativeSeparators(pluginPath), loader.errorString());
                }
            }
        }

        if (lines.isEmpty())
        {
            lines << QStringLiteral("[db] qsqlmysql plugin binary not found in libraryPaths: %1").arg(libraryPaths.join(QStringLiteral("; ")));
        }
        return lines;
    }
}

// 生命周期：创建进程、搭建界面并释放资源。
// 初始化主窗口、子进程和默认界面状态。
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    m_trainingProcess = new QProcess(this);
    m_toolProcess = new QProcess(this);
    buildUi();
    connectSignals();
    resize(1500, 920);
    setWindowTitle(tr("YOLO 标注与训练平台"));
    updateNavigationState();
    updateSelectionInfo();
    statusBar()->showMessage(tr("请先导入图片并配置类别，然后导出 YOLO 数据集或启动训练。"), 6000);
}

// 退出前同步标注缓存、停止子进程并关闭数据库连接。
MainWindow::~MainWindow()
{
    syncCurrentAnnotationsToCache();
    if (m_trainingProcess->state() != QProcess::NotRunning)
    {
        m_trainingProcess->kill();
        m_trainingProcess->waitForFinished(2000);
    }
    if (m_toolProcess->state() != QProcess::NotRunning)
    {
        m_toolProcess->kill();
        m_toolProcess->waitForFinished(2000);
    }
    if (m_database.isValid())
    {
        const QString connName = m_database.connectionName();
        m_database.close();
        m_database = QSqlDatabase();
        if (!connName.isEmpty() && QSqlDatabase::contains(connName))
        {
            QSqlDatabase::removeDatabase(connName);
        }
    }
    delete ui;
}

// 界面初始化：构建主界面、工具栏、侧边栏和信号连接。

// 创建工具栏、画布、侧边栏和训练/推理分页控件。
void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(8, 8, 8, 8);
    m_canvas = new CanvasWidget(this);
    layout->addWidget(m_canvas, 1);
    setCentralWidget(central);

    auto *toolBar = addToolBar(tr("主工具栏"));
    toolBar->setMovable(false);
    toolBar->addAction(tr("导入图片"), this, &MainWindow::importSingleImage);
    toolBar->addAction(tr("导入文件夹"), this, &MainWindow::importImageFolder);
    toolBar->addSeparator();

    m_prevButton = new QPushButton(tr("上一张"), this);
    m_nextButton = new QPushButton(tr("下一张"), this);
    m_exportButton = new QPushButton(tr("导出当前图片"), this);
    m_exportDatasetButton = new QPushButton(tr("导出数据集"), this);
    m_deleteButton = new QPushButton(tr("删除选中框"), this);
    m_clearButton = new QPushButton(tr("清空当前图"), this);
    toolBar->addWidget(m_prevButton);
    toolBar->addWidget(m_nextButton);
    toolBar->addSeparator();
    toolBar->addAction(tr("放大"), m_canvas, &CanvasWidget::zoomIn);
    toolBar->addAction(tr("缩小"), m_canvas, &CanvasWidget::zoomOut);
    toolBar->addAction(tr("左旋"), m_canvas, &CanvasWidget::rotateLeft);
    toolBar->addAction(tr("右旋"), m_canvas, &CanvasWidget::rotateRight);
    toolBar->addAction(tr("重置视图"), m_canvas, &CanvasWidget::resetView);
    toolBar->addSeparator();
    toolBar->addWidget(m_exportButton);
    toolBar->addWidget(m_exportDatasetButton);
    toolBar->addWidget(m_deleteButton);
    toolBar->addWidget(m_clearButton);

    m_sideDock = new QDockWidget(tr("工作区"), this);
    m_sideDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    auto *dockContent = new QWidget(m_sideDock);
    auto *dockLayout = new QVBoxLayout(dockContent);
    auto *tabs = new QTabWidget(dockContent);

    auto *annotationTab = new QWidget(tabs);
    auto *annotationLayout = new QVBoxLayout(annotationTab);
    m_imageListWidget = new QListWidget(annotationTab);
    m_classConfigEdit = new QLineEdit(annotationTab);
    m_classCombo = new QComboBox(annotationTab);
    m_applyClassButton = new QPushButton(tr("解析类别"), annotationTab);
    m_selectionInfoLabel = new QLabel(tr("当前未选中标注框。"), annotationTab);
    m_selectionInfoLabel->setWordWrap(true);
    m_classConfigEdit->setPlaceholderText(tr("示例：0:person,1:car,2:box"));
    annotationLayout->addWidget(new QLabel(tr("图片列表"), annotationTab));
    annotationLayout->addWidget(m_imageListWidget, 1);
    annotationLayout->addWidget(new QLabel(tr("类别配置"), annotationTab));
    annotationLayout->addWidget(m_classConfigEdit);
    annotationLayout->addWidget(m_applyClassButton);
    annotationLayout->addWidget(m_classCombo);
    annotationLayout->addWidget(new QLabel(tr("选中信息"), annotationTab));
    annotationLayout->addWidget(m_selectionInfoLabel);
    annotationLayout->addStretch(1);

    auto *datasetTab = new QWidget(tabs);
    auto *datasetLayout = new QFormLayout(datasetTab);
    m_outputDirEdit = new QLineEdit(datasetTab);
    m_datasetNameEdit = new QLineEdit(datasetTab);
    m_datasetNameEdit->setPlaceholderText(tr("my_dataset"));
    m_valRatioSpin = new QDoubleSpinBox(datasetTab);
    m_valRatioSpin->setRange(0.05, 0.5);
    m_valRatioSpin->setSingleStep(0.05);
    m_valRatioSpin->setValue(0.2);
    auto *outputRow = new QWidget(datasetTab);
    auto *outputRowLayout = new QHBoxLayout(outputRow);
    outputRowLayout->setContentsMargins(0, 0, 0, 0);
    auto *outputButton = new QPushButton(tr("浏览"), datasetTab);
    outputRowLayout->addWidget(m_outputDirEdit, 1);
    outputRowLayout->addWidget(outputButton);
    datasetLayout->addRow(tr("导出根目录"), outputRow);
    datasetLayout->addRow(tr("数据集名称"), m_datasetNameEdit);
    datasetLayout->addRow(tr("验证集比例"), m_valRatioSpin);

    auto *trainingTab = new QWidget(tabs);
    auto *trainingLayout = new QVBoxLayout(trainingTab);
    auto *scriptForm = new QFormLayout();
    m_pythonPathEdit = new QLineEdit(trainingTab);
    m_resultOutputDirEdit = new QLineEdit(trainingTab);
    m_trainingScriptEdit = new QLineEdit(trainingTab);
    m_pythonPathEdit->setText("D:/Anaconda3/envs/yolo/python.exe");
    m_resultOutputDirEdit->setText(QDir(QCoreApplication::applicationDirPath()).filePath("results"));
    m_trainingScriptEdit->setText(defaultTrainingScriptPath());

    auto *pythonRow = new QWidget(trainingTab);
    auto *pythonLayout = new QHBoxLayout(pythonRow);
    pythonLayout->setContentsMargins(0, 0, 0, 0);
    auto *pythonButton = new QPushButton(tr("浏览"), trainingTab);
    pythonLayout->addWidget(m_pythonPathEdit, 1);
    pythonLayout->addWidget(pythonButton);

    auto *scriptRow = new QWidget(trainingTab);
    auto *scriptLayout = new QHBoxLayout(scriptRow);
    scriptLayout->setContentsMargins(0, 0, 0, 0);
    auto *scriptButton = new QPushButton(tr("浏览"), trainingTab);
    scriptLayout->addWidget(m_trainingScriptEdit, 1);
    scriptLayout->addWidget(scriptButton);

    auto *resultOutputRow = new QWidget(trainingTab);
    auto *resultOutputLayout = new QHBoxLayout(resultOutputRow);
    resultOutputLayout->setContentsMargins(0, 0, 0, 0);
    auto *resultOutputButton = new QPushButton(tr("浏览"), trainingTab);
    resultOutputLayout->addWidget(m_resultOutputDirEdit, 1);
    resultOutputLayout->addWidget(resultOutputButton);

    scriptForm->addRow(tr("Python 解释器"), pythonRow);
    scriptForm->addRow(tr("结果 txt 输出"), resultOutputRow);
    scriptForm->addRow(tr("训练脚本"), scriptRow);

    m_datasetListWidget = new QListWidget(trainingTab);
    auto *datasetButtonRow = new QWidget(trainingTab);
    auto *datasetButtonLayout = new QHBoxLayout(datasetButtonRow);
    datasetButtonLayout->setContentsMargins(0, 0, 0, 0);
    auto *addDatasetButton = new QPushButton(tr("添加数据集"), trainingTab);
    auto *removeDatasetButton = new QPushButton(tr("移除选中"), trainingTab);
    datasetButtonLayout->addWidget(addDatasetButton);
    datasetButtonLayout->addWidget(removeDatasetButton);

    auto *paramForm = new QFormLayout();
    m_epochSpin = new QSpinBox(trainingTab);
    m_batchSpin = new QSpinBox(trainingTab);
    m_lrSpin = new QDoubleSpinBox(trainingTab);
    m_modelEdit = new QLineEdit(trainingTab);
    m_projectNameEdit = new QLineEdit(trainingTab);
    m_quantizationCombo = new QComboBox(trainingTab);
    m_epochSpin->setRange(1, 5000);
    m_epochSpin->setValue(100);
    m_batchSpin->setRange(1, 512);
    m_batchSpin->setValue(16);
    m_lrSpin->setRange(0.000001, 1.0);
    m_lrSpin->setDecimals(6);
    m_lrSpin->setValue(0.01);
    m_modelEdit->setText("yolo11n.pt");
    m_projectNameEdit->setText("qt_training_run");
    m_quantizationCombo->addItem("none", "none");
    // m_quantizationCombo->addItem("ptq-int8", "ptq_int8");
    m_quantizationCombo->addItem("dynamic-int8", "dynamic_int8");
    m_quantizationCombo->addItem("static-int8", "static_int8");
    // m_quantizationCombo->addItem("ptq-int4", "ptq_int4");
    paramForm->addRow(tr("训练轮数"), m_epochSpin);
    paramForm->addRow(tr("批次大小"), m_batchSpin);
    paramForm->addRow(tr("学习率"), m_lrSpin);
    paramForm->addRow(tr("基础模型"), m_modelEdit);
    paramForm->addRow(tr("项目名称"), m_projectNameEdit);
    paramForm->addRow(tr("量化方式"), m_quantizationCombo);

    auto *controlRow = new QWidget(trainingTab);
    auto *controlLayout = new QHBoxLayout(controlRow);
    controlLayout->setContentsMargins(0, 0, 0, 0);
    m_startTrainingButton = new QPushButton(tr("开始训练"), trainingTab);
    m_stopTrainingButton = new QPushButton(tr("停止"), trainingTab);
    m_exportResultsButton = new QPushButton(tr("导出结果"), trainingTab);
    m_stopTrainingButton->setEnabled(false);
    controlLayout->addWidget(m_startTrainingButton);
    controlLayout->addWidget(m_stopTrainingButton);
    controlLayout->addWidget(m_exportResultsButton);

    m_trainingLogEdit = new QPlainTextEdit(trainingTab);
    m_trainingLogEdit->setReadOnly(true);
    m_trainingLogEdit->setMaximumBlockCount(5000);

    trainingLayout->addLayout(scriptForm);
    trainingLayout->addWidget(new QLabel(tr("训练数据集"), trainingTab));
    trainingLayout->addWidget(m_datasetListWidget, 1);
    trainingLayout->addWidget(datasetButtonRow);
    trainingLayout->addLayout(paramForm);
    trainingLayout->addWidget(controlRow);
    trainingLayout->addWidget(new QLabel(tr("实时日志"), trainingTab));
    trainingLayout->addWidget(m_trainingLogEdit, 2);

    tabs->addTab(annotationTab, tr("标注"));
    tabs->addTab(datasetTab, tr("数据集导出"));
    tabs->addTab(trainingTab, tr("训练"));
    dockLayout->addWidget(tabs);
    m_sideDock->setWidget(dockContent);
    addDockWidget(Qt::RightDockWidgetArea, m_sideDock);

    connect(outputButton, &QPushButton::clicked, this, &MainWindow::chooseOutputDirectory);
    connect(resultOutputButton, &QPushButton::clicked, this, &MainWindow::chooseResultOutputDirectory);
    connect(pythonButton, &QPushButton::clicked, this, &MainWindow::choosePythonExecutable);
    connect(scriptButton, &QPushButton::clicked, this, &MainWindow::chooseTrainingScript);
    connect(addDatasetButton, &QPushButton::clicked, this, &MainWindow::addDatasetToTrainingList);
    connect(removeDatasetButton, &QPushButton::clicked, this, &MainWindow::removeSelectedDataset);

    auto *inferenceTab = new QWidget(tabs);
    auto *inferenceLayout = new QVBoxLayout(inferenceTab);
    auto *modelHeaderRow = new QWidget(inferenceTab);
    auto *modelHeaderLayout = new QHBoxLayout(modelHeaderRow);
    modelHeaderLayout->setContentsMargins(0, 0, 0, 0);
    modelHeaderLayout->addWidget(new QLabel(tr("已训练权重"), inferenceTab));
    modelHeaderLayout->addStretch(1);
    m_refreshModelsButton = new QPushButton(tr("刷新模型"), inferenceTab);
    modelHeaderLayout->addWidget(m_refreshModelsButton);
    m_modelListWidget = new QListWidget(inferenceTab);

    auto *inferForm = new QFormLayout();
    auto *imagePickRow = new QWidget(inferenceTab);
    auto *imagePickLayout = new QHBoxLayout(imagePickRow);
    imagePickLayout->setContentsMargins(0, 0, 0, 0);
    m_inferenceImageEdit = new QLineEdit(inferenceTab);
    auto *chooseImageFolderButton = new QPushButton(tr("选择文件夹"), inferenceTab);
    auto *chooseImageButton = new QPushButton(tr("选择图片"), inferenceTab);
    imagePickLayout->addWidget(m_inferenceImageEdit, 1);
    imagePickLayout->addWidget(chooseImageButton);
    imagePickLayout->addWidget(chooseImageFolderButton);

    auto *modelPickRow = new QWidget(inferenceTab);
    auto *modelPickLayout = new QHBoxLayout(modelPickRow);
    modelPickLayout->setContentsMargins(0, 0, 0, 0);
    m_inferenceModelEdit = new QLineEdit(inferenceTab);
    auto *outputPickRow = new QWidget(inferenceTab);
    auto *outputPickLayout = new QHBoxLayout(outputPickRow);
    outputPickLayout->setContentsMargins(0, 0, 0, 0);
    m_inferenceOutputEditPath = new QLineEdit(inferenceTab);
    auto *chooseOutputImageButton = new QPushButton(tr("导出图片"), inferenceTab);
    auto *chooseOutputFolderButton = new QPushButton(tr("导出文件夹"), inferenceTab);
    auto *chooseModelButton = new QPushButton(tr("选择权重"), inferenceTab);
    modelPickLayout->addWidget(m_inferenceModelEdit, 1);
    modelPickLayout->addWidget(chooseModelButton);
    outputPickLayout->addWidget(m_inferenceOutputEditPath, 1);
    outputPickLayout->addWidget(chooseOutputImageButton);
    outputPickLayout->addWidget(chooseOutputFolderButton);

    inferForm->addRow(tr("待测图片"), imagePickRow);
    inferForm->addRow(tr("检测权重"), modelPickRow);

    m_runInferenceButton = new QPushButton(tr("开始检测"), inferenceTab);
    inferForm->addRow(tr("导出路径"), outputPickRow);
    m_inferenceResultListWidget = new QListWidget(inferenceTab);
    m_inferenceResultListWidget->setMinimumHeight(110);
    m_inferenceResultListWidget->setAlternatingRowColors(true);
    m_inferenceOutputEdit = new QPlainTextEdit(inferenceTab);
    m_inferenceOutputEdit->setReadOnly(true);
    m_inferenceOutputEdit->setMaximumBlockCount(3000);

    inferenceLayout->addWidget(modelHeaderRow);
    inferenceLayout->addWidget(m_modelListWidget, 1);
    inferenceLayout->addLayout(inferForm);
    inferenceLayout->addWidget(m_runInferenceButton);
    inferenceLayout->addWidget(new QLabel(tr("检测结果（点击切换图片）"), inferenceTab));
    inferenceLayout->addWidget(m_inferenceResultListWidget, 1);
    inferenceLayout->addWidget(new QLabel(tr("检测日志"), inferenceTab));
    inferenceLayout->addWidget(m_inferenceOutputEdit, 1);
    tabs->addTab(inferenceTab, tr("检测"));

    connect(m_refreshModelsButton, &QPushButton::clicked, this, &MainWindow::refreshModelList);
    connect(chooseImageButton, &QPushButton::clicked, this, &MainWindow::chooseInferenceImage);
    connect(chooseImageFolderButton, &QPushButton::clicked, this, &MainWindow::chooseInferenceFolder);
    connect(chooseModelButton, &QPushButton::clicked, this, &MainWindow::chooseInferenceModel);
    connect(chooseOutputImageButton, &QPushButton::clicked, this, &MainWindow::chooseInferenceOutputImage);
    connect(chooseOutputFolderButton, &QPushButton::clicked, this, &MainWindow::chooseInferenceOutputFolder);
    refreshModelList();
}


// 连接按钮、列表、画布和子进程信号。
void MainWindow::connectSignals()
{
    connect(m_prevButton, &QPushButton::clicked, this, &MainWindow::showPreviousImage);
    connect(m_nextButton, &QPushButton::clicked, this, &MainWindow::showNextImage);
    connect(m_exportButton, &QPushButton::clicked, this, &MainWindow::exportCurrentImage);
    connect(m_exportDatasetButton, &QPushButton::clicked, this, &MainWindow::exportDataset);
    connect(m_deleteButton, &QPushButton::clicked, this, &MainWindow::deleteSelectedBox);
    connect(m_clearButton, &QPushButton::clicked, this, &MainWindow::clearCurrentBoxes);
    connect(m_applyClassButton, &QPushButton::clicked, this, &MainWindow::applyClassConfig);
    connect(m_classCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onClassSelectionChanged(int)));
    connect(m_imageListWidget, &QListWidget::currentRowChanged, this, &MainWindow::showImageFromListRow);
    connect(m_canvas, &CanvasWidget::selectionChanged, this, &MainWindow::onCanvasSelectionChanged);
    connect(m_canvas, &CanvasWidget::selectionCleared, this, &MainWindow::onCanvasSelectionCleared);
    connect(m_canvas, &CanvasWidget::annotationsChanged, this, &MainWindow::onCanvasAnnotationsChanged);
    connect(m_canvas, &CanvasWidget::statusMessage, this, [this](const QString &message)
            { statusBar()->showMessage(message, 4000); });
    connect(m_startTrainingButton, &QPushButton::clicked, this, &MainWindow::startTraining);
    connect(m_stopTrainingButton, &QPushButton::clicked, this, &MainWindow::stopTraining);
    connect(m_exportResultsButton, &QPushButton::clicked, this, &MainWindow::exportResultsToText);
    // 监听训练进程输出、错误、结束和启动失败等状态，用于实时更新训练日志。
    connect(m_trainingProcess, &QProcess::readyReadStandardOutput, this, &MainWindow::handleTrainingStdout);
    connect(m_trainingProcess, &QProcess::readyReadStandardError, this, &MainWindow::handleTrainingStderr);
    connect(m_trainingProcess, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(handleTrainingFinished(int, QProcess::ExitStatus)));
    connect(m_trainingProcess, &QProcess::errorOccurred, this, &MainWindow::handleTrainingError);

    // 点击推理按钮后执行检测；双击模型列表时把模型路径填入推理模型输入框。
    connect(m_runInferenceButton, &QPushButton::clicked, this, &MainWindow::runInference);
    connect(m_inferenceResultListWidget, &QListWidget::currentRowChanged, this, &MainWindow::showInferenceResultRow);
    connect(m_modelListWidget, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item)
            {
        if (item != nullptr) {
            m_inferenceModelEdit->setText(item->data(Qt::UserRole).toString());
        } });

    // 监听辅助工具进程输出、错误、结束和异常状态，用于显示工具执行结果。
    connect(m_toolProcess, &QProcess::readyReadStandardOutput, this, &MainWindow::handleToolStdout);
    connect(m_toolProcess, &QProcess::readyReadStandardError, this, &MainWindow::handleToolStderr);
    connect(m_toolProcess, SIGNAL(finished(int, QProcess::ExitStatus)), this, SLOT(handleToolFinished(int, QProcess::ExitStatus)));
    connect(m_toolProcess, &QProcess::errorOccurred, this, &MainWindow::handleToolError);
}

// 图片导入与浏览：加载图片、切换列表项并维护窗口状态。

// 通过文件对话框导入单张图片。
void MainWindow::importSingleImage()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("选择图片"), QString(), tr("图片文件 (*.jpg *.jpeg *.png *.bmp)"));
    if (!path.isEmpty())
    {
        loadImages(QStringList() << path);
    }
}


// 扫描文件夹中的支持格式图片并导入列表。
void MainWindow::importImageFolder()
{
    const QString dirPath = QFileDialog::getExistingDirectory(this, tr("选择图片文件夹"));
    if (dirPath.isEmpty())
    {
        return;
    }

    QDir dir(dirPath);
    const QStringList images = dir.entryList(QStringList() << "*.jpg" << "*.jpeg" << "*.png" << "*.bmp",
                                             QDir::Files | QDir::NoDotAndDotDot,
                                             QDir::Name);
    if (images.isEmpty())
    {
        QMessageBox::warning(this, tr("导入失败"), tr("该文件夹中没有找到支持的图片文件。"));
        return;
    }

    QStringList paths;
    for (const QString &name : images)
    {
        paths << dir.absoluteFilePath(name);
    }
    loadImages(paths);
}


// 合并新图片路径，去重后加载第一张可用图片。
void MainWindow::loadImages(const QStringList &paths)
{
    syncCurrentAnnotationsToCache();
    m_imageFiles = paths;
    m_currentImageIndex = -1;
    updateImageList();
    switchToImage(0);

    const QFileInfo firstInfo(paths.first());
    if (m_outputDirEdit->text().trimmed().isEmpty())
    {
        m_outputDirEdit->setText(firstInfo.absolutePath());
    }
    if (m_datasetNameEdit->text().trimmed().isEmpty())
    {
        m_datasetNameEdit->setText(firstInfo.dir().dirName() + "_dataset");
    }
    statusBar()->showMessage(tr("已加载 %1 张图片。").arg(paths.size()), 4000);
}


// 切换到上一张图片。
void MainWindow::showPreviousImage()
{
    if (m_currentImageIndex > 0)
    {
        switchToImage(m_currentImageIndex - 1);
    }
}


// 切换到下一张图片。
void MainWindow::showNextImage()
{
    if (m_currentImageIndex >= 0 && m_currentImageIndex < m_imageFiles.size() - 1)
    {
        switchToImage(m_currentImageIndex + 1);
    }
}


// 根据图片列表行号切换当前图片。
void MainWindow::showImageFromListRow(int row)
{
    if (row >= 0 && row < m_imageFiles.size() && row != m_currentImageIndex)
    {
        switchToImage(row);
    }
}


// 保存旧图片标注并加载目标图片及其缓存标注。
void MainWindow::switchToImage(int index)
{
    if (index < 0 || index >= m_imageFiles.size())
    {
        return;
    }

    syncCurrentAnnotationsToCache();
    const QString imagePath = m_imageFiles.at(index);
    QImage image(imagePath);
    if (image.isNull())
    {
        QMessageBox::warning(this, tr("加载失败"), tr("无法读取图片：%1").arg(imagePath));
        return;
    }

    m_currentImageIndex = index;
    m_canvas->setImage(image);
    m_canvas->setAnnotations(m_annotationCache.value(imagePath));
    const bool blocked = m_imageListWidget->blockSignals(true);
    m_imageListWidget->setCurrentRow(index);
    m_imageListWidget->blockSignals(blocked);
    updateImageList();
    updateNavigationState();
    updateWindowTitle();
    updateSelectionInfo();
}


// 将画布上的当前标注写回内存缓存。
void MainWindow::syncCurrentAnnotationsToCache()
{
    const QString imagePath = currentImagePath();
    if (!imagePath.isEmpty() && m_canvas != nullptr)
    {
        m_annotationCache[imagePath] = m_canvas->annotations();
    }
}


// 刷新右侧图片列表并高亮当前项。
void MainWindow::updateImageList()
{
    const bool blocked = m_imageListWidget->blockSignals(true);
    m_imageListWidget->clear();
    for (const QString &imagePath : m_imageFiles)
    {
        QString text = relativeImageName(imagePath);
        const int boxCount = m_annotationCache.value(imagePath).size();
        if (boxCount > 0)
        {
            text += QString("  [%1]").arg(boxCount);
        }
        m_imageListWidget->addItem(text);
    }
    if (m_currentImageIndex >= 0 && m_currentImageIndex < m_imageListWidget->count())
    {
        m_imageListWidget->setCurrentRow(m_currentImageIndex);
    }
    m_imageListWidget->blockSignals(blocked);
}


// 根据图片数量和当前位置更新导航按钮状态。
void MainWindow::updateNavigationState()
{
    const bool hasImages = !m_imageFiles.isEmpty();
    m_prevButton->setEnabled(hasImages && m_currentImageIndex > 0);
    m_nextButton->setEnabled(hasImages && m_currentImageIndex >= 0 && m_currentImageIndex < m_imageFiles.size() - 1);
    m_exportButton->setEnabled(hasImages);
    m_exportDatasetButton->setEnabled(hasImages);
    m_deleteButton->setEnabled(hasImages);
    m_clearButton->setEnabled(hasImages);
}


// 根据当前图片更新窗口标题。
void MainWindow::updateWindowTitle()
{
    if (m_currentImageIndex < 0 || m_currentImageIndex >= m_imageFiles.size())
    {
        setWindowTitle(tr("YOLO 标注与训练平台"));
        return;
    }
    setWindowTitle(tr("YOLO 标注与训练平台 - %1 (%2/%3)")
                       .arg(relativeImageName(m_imageFiles.at(m_currentImageIndex)))
                       .arg(m_currentImageIndex + 1)
                       .arg(m_imageFiles.size()));
}

// 标注与类别：删除/清空框、解析类别配置并同步画布选择信息。

// 解析类别配置文本并刷新类别下拉框。
void MainWindow::applyClassConfig()
{
    QString errorMessage;
    const QMap<int, QString> classMap = parseClassConfig(m_classConfigEdit->text().trimmed(), &errorMessage);
    if (!errorMessage.isEmpty())
    {
        QMessageBox::warning(this, tr("类别配置错误"), errorMessage);
        return;
    }

    m_classMap = classMap;
    m_classCombo->clear();
    for (auto it = m_classMap.constBegin(); it != m_classMap.constEnd(); ++it)
    {
        m_classCombo->addItem(QString("%1 : %2").arg(it.key()).arg(it.value()), it.key());
    }

    if (m_classCombo->count() > 0)
    {
        m_classCombo->setCurrentIndex(0);
        onClassSelectionChanged(0);
    }
    else
    {
        m_canvas->setSelectedClass(-1, QString());
    }

    statusBar()->showMessage(tr("已加载 %1 个类别。").arg(m_classMap.size()), 4000);
}


// 删除画布中当前选中的标注框。
void MainWindow::deleteSelectedBox()
{
    m_canvas->removeSelectedAnnotation();
}


// 清空当前图片的所有标注框。
void MainWindow::clearCurrentBoxes()
{
    m_canvas->clearAllAnnotations();
}


// 类别下拉框变化时，同步当前绘制类别。
void MainWindow::onClassSelectionChanged(int index)
{
    if (index < 0)
    {
        m_canvas->setSelectedClass(-1, QString());
        return;
    }

    const int classIndex = m_classCombo->itemData(index).toInt();
    const QString className = m_classMap.value(classIndex);
    m_canvas->setSelectedClass(classIndex, className);

    if (!m_syncingClassCombo && m_canvas->selectedAnnotationIndex() >= 0)
    {
        m_canvas->updateSelectedAnnotationClass(classIndex, className);
    }
}


// 画布选中框变化时，同步类别下拉框和信息栏。
void MainWindow::onCanvasSelectionChanged(int index, const AnnotationBox &box)
{
    Q_UNUSED(index);
    const int comboIndex = m_classCombo->findData(box.classIndex);
    if (comboIndex >= 0 && m_classCombo->currentIndex() != comboIndex)
    {
        m_syncingClassCombo = true;
        m_classCombo->setCurrentIndex(comboIndex);
        m_syncingClassCombo = false;
    }
    updateSelectionInfo();
}


// 画布取消选择时刷新选中信息显示。
void MainWindow::onCanvasSelectionCleared()
{
    updateSelectionInfo();
}


// 标注变化时写回缓存并更新统计信息。
void MainWindow::onCanvasAnnotationsChanged()
{
    syncCurrentAnnotationsToCache();
    updateSelectionInfo();
    updateImageList();
}


// 更新当前选中框和标注数量提示。
void MainWindow::updateSelectionInfo()
{
    const int index = m_canvas->selectedAnnotationIndex();
    if (index < 0)
    {
        m_selectionInfoLabel->setText(tr("当前未选中标注框。\n当前图片标注数：%1").arg(m_annotationCache.value(currentImagePath()).size()));
        return;
    }

    const QList<AnnotationBox> boxes = m_canvas->annotations();
    if (index >= boxes.size())
    {
        m_selectionInfoLabel->setText(tr("当前未选中标注框。"));
        return;
    }

    const AnnotationBox &box = boxes.at(index);
    m_selectionInfoLabel->setText(tr("当前选中：%1:%2\nx=%3 y=%4 w=%5 h=%6")
                                      .arg(box.classIndex)
                                      .arg(box.className)
                                      .arg(box.rect.x())
                                      .arg(box.rect.y())
                                      .arg(box.rect.width())
                                      .arg(box.rect.height()));
}


// 将 index:name 配置文本解析为类别映射。
QMap<int, QString> MainWindow::parseClassConfig(const QString &text, QString *errorMessage) const
{
    QMap<int, QString> classMap;
    if (errorMessage != nullptr)
    {
        errorMessage->clear();
    }
    if (text.isEmpty())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("请输入类别配置，格式为 index:name,index:name。");
        }
        return classMap;
    }

    const QStringList parts = text.split(',', Qt::SkipEmptyParts);
    for (const QString &rawPart : parts)
    {
        const QString part = rawPart.trimmed();
        const int colonIndex = part.indexOf(':');
        if (colonIndex <= 0 || colonIndex == part.size() - 1)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = tr("配置项 \"%1\" 无效，请使用 index:name 格式。").arg(part);
            }
            return QMap<int, QString>();
        }
        bool ok = false;
        const int index = part.left(colonIndex).trimmed().toInt(&ok);
        const QString name = part.mid(colonIndex + 1).trimmed();
        if (!ok || name.isEmpty())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = tr("配置项 \"%1\" 无效，索引必须是数字且名称不能为空。").arg(part);
            }
            return QMap<int, QString>();
        }
        if (classMap.contains(index))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = tr("类别索引 %1 重复。").arg(index);
            }
            return QMap<int, QString>();
        }
        classMap.insert(index, name);
    }
    return classMap;
}

// 数据集导出：保存当前标签、构建 YOLO 数据集目录和 data.yaml。

// 选择图片标签和数据集导出的根目录。
void MainWindow::chooseOutputDirectory()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("选择导出根目录"), m_outputDirEdit->text().trimmed());
    if (!dir.isEmpty())
    {
        m_outputDirEdit->setText(dir);
    }
}


// 导出当前图片及其 YOLO 标签文件。
void MainWindow::exportCurrentImage()
{
    syncCurrentAnnotationsToCache();
    const QString imagePath = currentImagePath();
    if (imagePath.isEmpty())
    {
        QMessageBox::information(this, tr("提示"), tr("请先导入图片。"));
        return;
    }
    if (!ensureExportDirectoryReady())
    {
        return;
    }

    const QList<AnnotationBox> boxes = m_annotationCache.value(imagePath);
    if (boxes.isEmpty())
    {
        QMessageBox::information(this, tr("提示"), tr("当前图片没有标注框。"));
        return;
    }

    const QFileInfo sourceInfo(imagePath);
    const QString outputDir = m_outputDirEdit->text().trimmed();
    const QString imageTarget = QDir(outputDir).filePath(sourceInfo.fileName());
    const QString labelTarget = QDir(outputDir).filePath(sourceInfo.completeBaseName() + ".txt");

    if (!confirmOverwriteIfNeeded(imageTarget, labelTarget))
    {
        statusBar()->showMessage(tr("已跳过导出 %1").arg(sourceInfo.fileName()), 4000);
        return;
    }

    QString errorMessage;
    if (!copyImageWithOverwrite(imagePath, imageTarget, &errorMessage) ||
        !exportLabelFile(imagePath, boxes, labelTarget, &errorMessage))
    {
        QMessageBox::warning(this, tr("导出失败"), errorMessage);
        return;
    }

    const QString message = tr("已将图片和标签导出到 %1").arg(outputDir);
    statusBar()->showMessage(message, 8000);
    QMessageBox::information(this, tr("导出成功"), message);
}


// 按训练/验证比例导出完整 YOLO 数据集。
void MainWindow::exportDataset()
{
    syncCurrentAnnotationsToCache();
    if (m_imageFiles.isEmpty())
    {
        QMessageBox::information(this, tr("提示"), tr("请先导入并标注图片，再导出数据集。"));
        return;
    }
    if (!ensureExportDirectoryReady())
    {
        return;
    }
    if (m_classMap.isEmpty())
    {
        QMessageBox::warning(this, tr("缺少类别"), tr("导出前请先解析至少一个类别。"));
        return;
    }

    QString datasetName = m_datasetNameEdit->text().trimmed();
    if (datasetName.isEmpty())
    {
        datasetName = QString("dataset_%1").arg(QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss"));
        m_datasetNameEdit->setText(datasetName);
    }

    const QString datasetDir = QDir(m_outputDirEdit->text().trimmed()).filePath(datasetName);
    if (QDir(datasetDir).exists())
    {
        const QMessageBox::StandardButton button = QMessageBox::question(
            this,
            tr("数据集已存在"),
            tr("数据集文件夹已存在，是否覆盖其中的文件？\n%1").arg(datasetDir),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (button != QMessageBox::Yes)
        {
            return;
        }
    }

    ExportSummary summary;
    QString errorMessage;
    if (!buildDatasetExport(datasetDir, m_valRatioSpin->value(), true, &summary, &errorMessage))
    {
        QMessageBox::warning(this, tr("数据集导出失败"), errorMessage);
        return;
    }

    if (m_datasetListWidget->findItems(summary.datasetDir, Qt::MatchExactly).isEmpty())
    {
        m_datasetListWidget->addItem(summary.datasetDir);
    }

    const QString message = tr("数据集已导出：%1 | 训练集=%2，验证集=%3")
                                .arg(summary.datasetDir)
                                .arg(summary.trainCount)
                                .arg(summary.valCount);
    appendLogLine(QString("[dataset] %1").arg(message));
    statusBar()->showMessage(message, 8000);
    QMessageBox::information(this, tr("数据集导出成功"), message + tr("\nYAML 文件：%1").arg(summary.yamlPath));
}


// 检查并创建导出目录。
bool MainWindow::ensureExportDirectoryReady() const
{
    const QString outputDir = m_outputDirEdit->text().trimmed();
    if (outputDir.isEmpty())
    {
        QMessageBox::warning(const_cast<MainWindow *>(this), tr("导出失败"), tr("请选择导出根目录。"));
        return false;
    }
    QDir dir(outputDir);
    if (!dir.exists() && !dir.mkpath("."))
    {
        QMessageBox::warning(const_cast<MainWindow *>(this), tr("导出失败"), tr("无法创建导出目录：%1").arg(outputDir));
        return false;
    }
    return true;
}


// 目标图片或标签已存在时询问是否覆盖。
bool MainWindow::confirmOverwriteIfNeeded(const QString &imageTarget, const QString &labelTarget) const
{
    if (!QFileInfo::exists(imageTarget) && !QFileInfo::exists(labelTarget))
    {
        return true;
    }
    const QMessageBox::StandardButton button = QMessageBox::question(
        const_cast<MainWindow *>(this),
        tr("文件已存在"),
        tr("是否覆盖已有文件？\n%1\n%2").arg(imageTarget, labelTarget),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    return button == QMessageBox::Yes;
}


// 将标注框保存为 YOLO txt 标签格式。
bool MainWindow::exportLabelFile(const QString &imagePath, const QList<AnnotationBox> &boxes, const QString &labelPath, QString *errorMessage) const
{
    QImage image(imagePath);
    if (image.isNull())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("导出标签时无法读取图片：%1").arg(imagePath);
        }
        return false;
    }

    QFile::remove(labelPath);
    QFile labelFile(labelPath);
    if (!labelFile.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("无法写入标签文件：%1").arg(labelPath);
        }
        return false;
    }

    QTextStream out(&labelFile);
    out.setRealNumberNotation(QTextStream::FixedNotation);
    out.setRealNumberPrecision(6);
    for (const AnnotationBox &box : boxes)
    {
        out << box.classIndex << ' '
            << (box.rect.left() + box.rect.width() / 2.0) / image.width() << ' '
            << (box.rect.top() + box.rect.height() / 2.0) / image.height() << ' '
            << static_cast<double>(box.rect.width()) / image.width() << ' '
            << static_cast<double>(box.rect.height()) / image.height() << '\n';
    }
    return true;
}


// 复制图片到目标位置并处理覆盖。
bool MainWindow::copyImageWithOverwrite(const QString &sourcePath, const QString &targetPath, QString *errorMessage) const
{
    QFile::remove(targetPath);
    if (!QFile::copy(sourcePath, targetPath))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("无法复制图片到 %1").arg(targetPath);
        }
        return false;
    }
    return true;
}


// 创建 YOLO 数据集 images/labels 子目录。
bool MainWindow::createDatasetDirectories(const QString &datasetDir, QString *errorMessage) const
{
    QDir dir;
    const QStringList requiredDirs = {
        datasetDir,
        QDir(datasetDir).filePath("images/train"),
        QDir(datasetDir).filePath("images/val"),
        QDir(datasetDir).filePath("labels/train"),
        QDir(datasetDir).filePath("labels/val")};
    for (const QString &path : requiredDirs)
    {
        if (!dir.mkpath(path))
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = tr("无法创建数据集目录：%1").arg(path);
            }
            return false;
        }
    }
    return true;
}


// 写出 YOLO 训练所需的 data.yaml。
bool MainWindow::writeDatasetYaml(const QString &datasetDir, QString *errorMessage) const
{
    QFile yamlFile(QDir(datasetDir).filePath("data.yaml"));
    if (!yamlFile.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("无法在 %1 中写入 data.yaml").arg(datasetDir);
        }
        return false;
    }
    QTextStream out(&yamlFile);
    out << "path: " << datasetDir << '\n';
    out << "train: images/train\n";
    out << "val: images/val\n";
    out << "names:\n";
    for (auto it = m_classMap.constBegin(); it != m_classMap.constEnd(); ++it)
    {
        out << "  " << it.key() << ": " << it.value() << '\n';
    }
    return true;
}


// 拆分已标注图片并生成数据集文件。
bool MainWindow::buildDatasetExport(const QString &datasetDir, double valRatio, bool overwriteExisting, ExportSummary *summary, QString *errorMessage) const
{
    Q_UNUSED(overwriteExisting);
    if (!createDatasetDirectories(datasetDir, errorMessage))
    {
        return false;
    }

    QStringList annotatedImages;
    for (const QString &imagePath : m_imageFiles)
    {
        if (!m_annotationCache.value(imagePath).isEmpty())
        {
            annotatedImages << imagePath;
        }
    }
    if (annotatedImages.isEmpty())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("没有可用于导出的已标注图片。");
        }
        return false;
    }

    const int valCount = qMax(1, qRound(annotatedImages.size() * valRatio));
    QSet<int> valIndexes;
    while (valIndexes.size() < valCount && valIndexes.size() < annotatedImages.size())
    {
        valIndexes.insert(QRandomGenerator::global()->bounded(annotatedImages.size()));
    }

    int trainCounter = 0;
    int valCounter = 0;
    for (int i = 0; i < annotatedImages.size(); ++i)
    {
        const QString imagePath = annotatedImages.at(i);
        const QFileInfo info(imagePath);
        const QString split = valIndexes.contains(i) ? "val" : "train";
        const QString imageTarget = QDir(datasetDir).filePath(QString("images/%1/%2").arg(split, info.fileName()));
        const QString labelTarget = QDir(datasetDir).filePath(QString("labels/%1/%2.txt").arg(split, info.completeBaseName()));
        if (!copyImageWithOverwrite(imagePath, imageTarget, errorMessage) ||
            !exportLabelFile(imagePath, m_annotationCache.value(imagePath), labelTarget, errorMessage))
        {
            return false;
        }
        if (split == "val")
        {
            ++valCounter;
        }
        else
        {
            ++trainCounter;
        }
    }

    if (!writeDatasetYaml(datasetDir, errorMessage))
    {
        return false;
    }
    if (summary != nullptr)
    {
        summary->datasetDir = datasetDir;
        summary->yamlPath = QDir(datasetDir).filePath("data.yaml");
        summary->trainCount = trainCounter;
        summary->valCount = valCounter;
    }
    return true;
}

// 训练流程：选择脚本/解释器、维护训练数据集列表并读取训练进程输出。

// 选择 Python 训练脚本路径。
void MainWindow::chooseTrainingScript()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("选择 Python 训练脚本"), m_trainingScriptEdit->text().trimmed(), tr("Python 文件 (*.py)"));
    if (!path.isEmpty())
    {
        m_trainingScriptEdit->setText(path);
    }
}


// 选择 Python 解释器路径。
void MainWindow::choosePythonExecutable()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("选择 Python 解释器"), m_pythonPathEdit->text().trimmed(), tr("Python 可执行文件 (python.exe python)"));
    if (!path.isEmpty())
    {
        m_pythonPathEdit->setText(path);
    }
}


// 添加一个已导出的 YOLO 数据集到训练列表。
void MainWindow::addDatasetToTrainingList()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("选择已导出的数据集文件夹"), m_outputDirEdit->text().trimmed());
    if (dir.isEmpty())
    {
        return;
    }
    if (!QFileInfo::exists(QDir(dir).filePath("data.yaml")))
    {
        QMessageBox::warning(this, tr("无效数据集"), tr("所选文件夹中不包含 data.yaml。"));
        return;
    }
    if (m_datasetListWidget->findItems(dir, Qt::MatchExactly).isEmpty())
    {
        m_datasetListWidget->addItem(dir);
    }
}


// 从训练列表移除当前选中的数据集。
void MainWindow::removeSelectedDataset()
{
    delete m_datasetListWidget->takeItem(m_datasetListWidget->currentRow());
}


// 组装参数并启动 Python 训练子进程。
void MainWindow::startTraining()
{
    if (m_trainingProcess->state() != QProcess::NotRunning)
    {
        QMessageBox::information(this, tr("训练中"), tr("当前已有训练进程在运行。"));
        return;
    }

    const QString pythonExe = m_pythonPathEdit->text().trimmed();
    const QString scriptPath = m_trainingScriptEdit->text().trimmed();
    if (pythonExe.isEmpty())
    {
        QMessageBox::warning(this, tr("缺少 Python"), tr("请选择 Python 解释器。"));
        return;
    }
    if (scriptPath.isEmpty() || !QFileInfo::exists(scriptPath))
    {
        QMessageBox::warning(this, tr("缺少脚本"), tr("请选择有效的训练脚本。"));
        return;
    }
    if (currentTrainingDatasetArg().isEmpty())
    {
        QMessageBox::warning(this, tr("缺少数据集"), tr("请至少添加一个已导出的数据集。"));
        return;
    }

    QStringList arguments;
    arguments << scriptPath
              << "--datasets" << currentTrainingDatasetArg()
              << "--epochs" << QString::number(m_epochSpin->value())
              << "--batch" << QString::number(m_batchSpin->value())
              << "--lr" << QString::number(m_lrSpin->value(), 'f', 6)
              << "--model" << m_modelEdit->text().trimmed()
              << "--project-name" << m_projectNameEdit->text().trimmed()
              << "--quantization" << m_quantizationCombo->currentData().toString()
              << "--db-path" << QDir(QCoreApplication::applicationDirPath()).filePath("training_records.db");

    appendLogLine(QString("[train] starting: %1 %2").arg(pythonExe, arguments.join(' ')));
    m_lastModelPath.clear();
    m_startTrainingButton->setEnabled(false);
    m_stopTrainingButton->setEnabled(true);

    m_trainingProcess->setProgram(pythonExe);
    m_trainingProcess->setArguments(arguments);
    m_trainingProcess->setProcessChannelMode(QProcess::SeparateChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONIOENCODING", "utf-8");
    env.insert("PYTHONUTF8", "1");
    m_trainingProcess->setProcessEnvironment(env);
    m_trainingProcess->start();

    if (!m_trainingProcess->waitForStarted(3000))
    {
        m_startTrainingButton->setEnabled(true);
        m_stopTrainingButton->setEnabled(false);
        QMessageBox::warning(this, tr("启动失败"), tr("启动 Python 训练进程失败。"));
    }
}


// 请求停止正在运行的训练进程。
void MainWindow::stopTraining()
{
    if (m_trainingProcess->state() != QProcess::NotRunning)
    {
        appendLogLine("[train] stop requested by user");
        m_trainingProcess->kill();
    }
}


// 读取训练进程标准输出并捕获模型路径。
void MainWindow::handleTrainingStdout()
{
    const QString text = stripAnsiSequences(QString::fromUtf8(m_trainingProcess->readAllStandardOutput()));
    for (const QString &rawLine : text.split('\n', Qt::SkipEmptyParts))
    {
        const QString line = rawLine.trimmed();
        if (line.startsWith("MODEL_PATH="))
        {
            m_lastModelPath = line.mid(QString("MODEL_PATH=").size()).trimmed();
        }
        appendLogLine(line);
    }
}


// 读取训练进程错误输出并写入日志。
void MainWindow::handleTrainingStderr()
{
    const QString text = stripAnsiSequences(QString::fromUtf8(m_trainingProcess->readAllStandardError()));
    for (const QString &line : text.split('\n', Qt::SkipEmptyParts))
    {
        appendLogLine(QString("[stderr] %1").arg(line.trimmed()));
    }
}


// 训练结束后恢复按钮、刷新模型并保存记录。
void MainWindow::handleTrainingFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    m_startTrainingButton->setEnabled(true);
    m_stopTrainingButton->setEnabled(false);

    const QString status = (exitStatus == QProcess::NormalExit && exitCode == 0) ? "success" : "failed";
    const QString message = tr("训练结束，退出码：%1。").arg(exitCode);
    appendLogLine(QString("[train] %1").arg(message));
    saveTrainingRecord(status, message, m_lastModelPath);
    refreshModelList();
    if (!m_lastModelPath.isEmpty() && QFileInfo::exists(m_lastModelPath) && m_inferenceModelEdit != nullptr)
    {
        m_inferenceModelEdit->setText(m_lastModelPath);
        appendLogLine(QString("[infer] 已自动加载新模型：%1").arg(m_lastModelPath));
    }
    statusBar()->showMessage(message, 8000);
}


// 处理训练进程启动或运行错误。
void MainWindow::handleTrainingError(QProcess::ProcessError error)
{
    Q_UNUSED(error);
    m_startTrainingButton->setEnabled(true);
    m_stopTrainingButton->setEnabled(false);
    const QString message = m_trainingProcess->errorString();
    appendLogLine(QString("[train-error] %1").arg(message));
    saveTrainingRecord("error", message, m_lastModelPath);
    statusBar()->showMessage(message, 8000);
}


// 扫描 runs/models 目录并刷新模型列表。
void MainWindow::refreshModelList()
{
    if (m_modelListWidget == nullptr)
    {
        return;
    }

    m_modelListWidget->clear();

    const QStringList roots = {
        QDir(QCoreApplication::applicationDirPath()).filePath("runs"),
        QDir(QCoreApplication::applicationDirPath()).filePath("../runs"),
        QDir(QCoreApplication::applicationDirPath()).filePath("../../runs"),
        QDir(QCoreApplication::applicationDirPath()).filePath("models"),
        QDir(QCoreApplication::applicationDirPath()).filePath("../models"),
        QDir(QCoreApplication::applicationDirPath()).filePath("../../models"),
    };

    QSet<QString> seen;
    for (const QString &rootPath : roots)
    {
        QDirIterator it(QDir::cleanPath(rootPath), QStringList() << "*.pt" << "*.onnx", QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
        {
            const QString path = QDir::cleanPath(it.next());
            if (seen.contains(path))
            {
                continue;
            }
            seen.insert(path);
            auto *item = new QListWidgetItem(path, m_modelListWidget);
            item->setData(Qt::UserRole, path);
            item->setToolTip(path);
        }
    }

    if (m_modelListWidget->count() > 0 && m_inferenceModelEdit->text().trimmed().isEmpty())
    {
        m_modelListWidget->setCurrentRow(0);
        m_inferenceModelEdit->setText(m_modelListWidget->item(0)->data(Qt::UserRole).toString());
    }
}


// 将训练数据集列表合并为脚本参数。
QString MainWindow::currentTrainingDatasetArg() const
{
    return currentDatasetExportPaths().join(";");
}


// 获取训练列表中所有数据集目录。
QStringList MainWindow::currentDatasetExportPaths() const
{
    QStringList paths;
    for (int i = 0; i < m_datasetListWidget->count(); ++i)
    {
        paths << m_datasetListWidget->item(i)->text();
    }
    return paths;
}


// 在常见相对路径中定位默认训练脚本。
QString MainWindow::defaultTrainingScriptPath() const
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath("scripts/train_yolo.py"),
        QDir(appDir).filePath("../scripts/train_yolo.py"),
        QDir(appDir).filePath("../../scripts/train_yolo.py"),
        QDir(appDir).filePath("../../../scripts/train_yolo.py")};
    for (const QString &candidate : candidates)
    {
        const QString clean = QDir::cleanPath(candidate);
        if (QFileInfo::exists(clean))
        {
            return clean;
        }
    }
    return QDir::cleanPath(candidates.first());
}

// 推理流程：选择输入、模型与输出位置，运行 Python 推理脚本并展示检测结果。

// 选择单张推理输入图片。
void MainWindow::chooseInferenceImage()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("选择待测图片"), QString(), tr("图片文件 (*.jpg *.jpeg *.png *.bmp)"));
    if (!path.isEmpty())
    {
        m_inferenceImageEdit->setText(path);
        QImage image(path);
        if (!image.isNull())
        {
            m_canvas->setImage(image);
            m_canvas->setAnnotations({});
        }
    }
}


// 选择批量推理输入文件夹。
void MainWindow::chooseInferenceFolder()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("选择待测图片文件夹"));
    if (!path.isEmpty())
    {
        m_inferenceImageEdit->setText(path);
    }
}


// 选择推理使用的模型文件。
void MainWindow::chooseInferenceModel()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("选择检测权重"), QString(), tr("模型文件 (*.pt *.onnx)"));
    if (!path.isEmpty())
    {
        m_inferenceModelEdit->setText(path);
    }
}


// 选择单图推理结果图片保存路径。
void MainWindow::chooseInferenceOutputImage()
{
    QString initialPath = m_inferenceOutputEditPath->text().trimmed();
    if (initialPath.isEmpty())
    {
        const QFileInfo sourceInfo(m_inferenceImageEdit->text().trimmed());
        if (sourceInfo.exists() && sourceInfo.isFile() && !sourceInfo.suffix().isEmpty())
        {
            initialPath = QDir(resultOutputDirectory()).filePath(sourceInfo.completeBaseName() + "_detected." + sourceInfo.suffix());
        }
        else
        {
            initialPath = QDir(resultOutputDirectory()).filePath("detected_result.png");
        }
    }

    const QString path = QFileDialog::getSaveFileName(
        this,
        tr("选择导出图片"),
        initialPath,
        tr("图片文件 (*.jpg *.jpeg *.png *.bmp)"));
    if (!path.isEmpty())
    {
        m_inferenceOutputEditPath->setText(path);
    }
}


// 选择批量推理结果图片保存目录。
void MainWindow::chooseInferenceOutputFolder()
{
    const QString current = m_inferenceOutputEditPath->text().trimmed();
    QString initialDir = resultOutputDirectory();
    if (QFileInfo(current).exists() && QFileInfo(current).isDir())
    {
        initialDir = current;
    }

    const QString path = QFileDialog::getExistingDirectory(this, tr("选择导出文件夹"), initialDir);
    if (!path.isEmpty())
    {
        m_inferenceOutputEditPath->setText(path);
    }
}


// 组装参数并启动 Python 推理子进程。
void MainWindow::runInference()
{
    if (m_toolProcess->state() != QProcess::NotRunning)
    {
        QMessageBox::information(this, tr("提示"), tr("当前已有检测进程在运行。"));
        return;
    }

    const QString imagePath = m_inferenceImageEdit->text().trimmed();
    const QString outputPath = m_inferenceOutputEditPath->text().trimmed();
    const QString modelPath = selectedModelPath();
    const QString pythonExe = m_pythonPathEdit->text().trimmed();
    const QString scriptPath = defaultInferenceScriptPath();

    const QFileInfo sourceInfo(imagePath);
    if (imagePath.isEmpty() || !sourceInfo.exists())
    {
        QMessageBox::warning(this, tr("缺少图片"), tr("请选择有效的待测图片。"));
        return;
    }
    if (modelPath.isEmpty() || !QFileInfo::exists(modelPath))
    {
        QMessageBox::warning(this, tr("缺少模型"), tr("请选择有效的检测权重文件。"));
        return;
    }
    if (pythonExe.isEmpty() || !QFileInfo::exists(pythonExe))
    {
        QMessageBox::warning(this, tr("缺少 Python"), tr("当前 Python 解释器无效。"));
        return;
    }
    if (!QFileInfo::exists(scriptPath))
    {
        QMessageBox::warning(this, tr("缺少脚本"), tr("未找到检测脚本：%1").arg(scriptPath));
        return;
    }

    if (!outputPath.isEmpty())
    {
        const QFileInfo outputInfo(outputPath);
        if (sourceInfo.isDir() && outputInfo.exists() && outputInfo.isFile())
        {
            QMessageBox::warning(this, tr("导出路径无效"), tr("批量检测时，导出路径必须是文件夹。"));
            return;
        }
    }

    m_inferenceOutputEdit->clear();
    m_pendingToolJsonLine.clear();
    m_inferenceResultItems = QJsonArray();
    m_inferenceResultListWidget->clear();
    m_runInferenceButton->setEnabled(false);
    m_canvas->setAnnotations({});
    m_lastInferenceImagePath = imagePath;
    m_lastInferenceModelPath = modelPath;

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONIOENCODING", "utf-8");
    env.insert("PYTHONUTF8", "1");
    m_toolProcess->setProcessEnvironment(env);
    m_toolProcess->setProgram(pythonExe);
    QStringList arguments = {scriptPath, "--model", modelPath, "--source", imagePath};
    if (!outputPath.isEmpty())
    {
        arguments << "--output" << outputPath;
    }
    m_toolProcess->setArguments(arguments);
    m_toolProcess->setProcessChannelMode(QProcess::SeparateChannels);
    m_toolProcess->start();
}


// 读取推理进程输出并缓存 JSON 结果行。
void MainWindow::handleToolStdout()
{
    const QString text = stripAnsiSequences(QString::fromUtf8(m_toolProcess->readAllStandardOutput()));
    for (const QString &rawLine : text.split('\n', Qt::SkipEmptyParts))
    {
        const QString line = rawLine.trimmed();
        if (line.startsWith("DETECTION_RESULT="))
        {
            m_pendingToolJsonLine = line.mid(QString("DETECTION_RESULT=").size()).trimmed();
            continue;
        }
        m_inferenceOutputEdit->appendPlainText(line);
    }
}


// 读取推理进程错误输出并写入日志。
void MainWindow::handleToolStderr()
{
    const QString text = stripAnsiSequences(QString::fromUtf8(m_toolProcess->readAllStandardError()));
    for (const QString &line : text.split('\n', Qt::SkipEmptyParts))
    {
        m_inferenceOutputEdit->appendPlainText(QString("[stderr] %1").arg(line.trimmed()));
    }
}


// 推理结束后解析检测结果、显示标注并保存记录。
void MainWindow::handleToolFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    m_runInferenceButton->setEnabled(true);
    if (exitStatus != QProcess::NormalExit || exitCode != 0)
    {
        m_inferenceOutputEdit->appendPlainText(tr("检测失败，退出码：%1").arg(exitCode));
        saveDetectionRecord("failed", tr("检测失败，退出码：%1").arg(exitCode), m_lastInferenceModelPath, m_lastInferenceImagePath, 0, QString());
        return;
    }

    if (m_pendingToolJsonLine.isEmpty())
    {
        m_inferenceOutputEdit->appendPlainText(tr("检测完成，但未收到结构化结果。"));
        saveDetectionRecord("failed", tr("检测完成，但未收到结构化结果。"), m_lastInferenceModelPath, m_lastInferenceImagePath, 0, QString());
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(m_pendingToolJsonLine.toUtf8());
    if (!doc.isObject())
    {
        m_inferenceOutputEdit->appendPlainText(tr("检测结果解析失败。"));
        saveDetectionRecord("failed", tr("检测结果解析失败。"), m_lastInferenceModelPath, m_lastInferenceImagePath, 0, m_pendingToolJsonLine);
        return;
    }

    const QJsonObject root = doc.object();
    m_inferenceResultItems = root.value("items").toArray();
    if (m_inferenceResultItems.isEmpty())
    {
        QJsonObject singleItem;
        singleItem.insert("image", root.value("image"));
        singleItem.insert("boxes", root.value("boxes"));
        singleItem.insert("exported_to", root.value("output"));
        m_inferenceResultItems.append(singleItem);
    }

    int totalBoxCount = 0;
    m_inferenceResultListWidget->clear();
    for (int index = 0; index < m_inferenceResultItems.size(); ++index)
    {
        const QJsonObject item = m_inferenceResultItems.at(index).toObject();
        const QString imagePath = item.value("image").toString();
        const int boxCount = item.value("boxes").toArray().size();
        totalBoxCount += boxCount;

        auto *listItem = new QListWidgetItem(
            tr("%1  （%2 个目标）").arg(QFileInfo(imagePath).fileName()).arg(boxCount),
            m_inferenceResultListWidget);
        listItem->setToolTip(imagePath);
    }

    m_inferenceOutputEdit->appendPlainText(
        tr("检测完成，已处理 %1 个输入，总目标数：%2")
            .arg(m_inferenceResultItems.size())
            .arg(totalBoxCount));
    const QString exportedTo = root.value("output").toString();
    if (!exportedTo.isEmpty())
    {
        m_inferenceOutputEdit->appendPlainText(tr("结果已导出到：%1").arg(exportedTo));
    }

    if (!m_inferenceResultItems.isEmpty())
    {
        m_inferenceResultListWidget->setCurrentRow(0);
    }

    const int recordBoxCount = root.value("box_count").toInt(totalBoxCount);
    const QString recordImagePath = root.value("source").toString(m_lastInferenceImagePath);
    saveDetectionRecord("success",
                        tr("检测完成，已处理 %1 张图片，共 %2 个目标。")
                            .arg(m_inferenceResultItems.size())
                            .arg(recordBoxCount),
                        m_lastInferenceModelPath,
                        recordImagePath,
                        recordBoxCount,
                        QString::fromUtf8(doc.toJson(QJsonDocument::Compact)));
}


// 在批量推理结果列表中切换当前展示的图片。
void MainWindow::showInferenceResultRow(int row)
{
    if (row < 0 || row >= m_inferenceResultItems.size())
    {
        return;
    }
    displayInferenceResult(m_inferenceResultItems.at(row).toObject());
}


// 将一张推理图片及其检测框显示到画布。
void MainWindow::displayInferenceResult(const QJsonObject &item)
{
    const QString imagePath = item.value("image").toString();
    const QImage image(imagePath);
    if (image.isNull())
    {
        m_inferenceOutputEdit->appendPlainText(tr("无法加载检测图片：%1").arg(imagePath));
        return;
    }

    QList<AnnotationBox> boxes;
    const QJsonArray boxArray = item.value("boxes").toArray();
    for (const QJsonValue &value : boxArray)
    {
        const QJsonObject boxObj = value.toObject();
        AnnotationBox box;
        box.classIndex = boxObj.value("class_index").toInt(-1);
        box.className = boxObj.value("class_name").toString();
        box.confidence = boxObj.value("confidence").toDouble(-1.0);
        box.rect = QRect(
            boxObj.value("x1").toInt(),
            boxObj.value("y1").toInt(),
            boxObj.value("x2").toInt() - boxObj.value("x1").toInt(),
            boxObj.value("y2").toInt() - boxObj.value("y1").toInt());
        boxes.append(box);
    }

    m_canvas->setImage(image);
    m_canvas->setAnnotations(boxes);
    statusBar()->showMessage(
        tr("检测结果：%1，目标数：%2")
            .arg(QFileInfo(imagePath).fileName())
            .arg(boxes.size()));
}


// 处理推理进程启动或运行错误。
void MainWindow::handleToolError(QProcess::ProcessError error)
{
    Q_UNUSED(error);
    m_runInferenceButton->setEnabled(true);
    m_inferenceOutputEdit->appendPlainText(QString("[tool-error] %1").arg(m_toolProcess->errorString()));
    saveDetectionRecord("error", m_toolProcess->errorString(), m_lastInferenceModelPath, m_lastInferenceImagePath, 0, QString());
}


// 获取当前推理模型路径。
QString MainWindow::selectedModelPath() const
{
    const QString explicitPath = m_inferenceModelEdit != nullptr ? m_inferenceModelEdit->text().trimmed() : QString();
    if (!explicitPath.isEmpty())
    {
        return explicitPath;
    }
    if (m_modelListWidget != nullptr && m_modelListWidget->currentItem() != nullptr)
    {
        return m_modelListWidget->currentItem()->data(Qt::UserRole).toString();
    }
    return QString();
}


// 在常见相对路径中定位默认推理脚本。
QString MainWindow::defaultInferenceScriptPath() const
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath("scripts/infer_yolo.py"),
        QDir(appDir).filePath("../scripts/infer_yolo.py"),
        QDir(appDir).filePath("../../scripts/infer_yolo.py"),
        QDir(appDir).filePath("../../../scripts/infer_yolo.py")};
    for (const QString &candidate : candidates)
    {
        const QString clean = QDir::cleanPath(candidate);
        if (QFileInfo::exists(clean))
        {
            return clean;
        }
    }
    return QDir::cleanPath(candidates.first());
}

// 结果保存：导出 txt，并把训练/推理记录写入 MySQL 或脚本记录。

// 选择训练和推理结果 txt 输出目录。
void MainWindow::chooseResultOutputDirectory()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("选择结果 txt 输出目录"), resultOutputDirectory());
    if (!dir.isEmpty() && m_resultOutputDirEdit != nullptr)
    {
        m_resultOutputDirEdit->setText(dir);
    }
}


// 手动导出当前训练和推理日志为 txt。
void MainWindow::exportResultsToText()
{
    const QString outputDir = resultOutputDirectory();
    QDir dir(outputDir);
    if (!dir.exists() && !dir.mkpath("."))
    {
        QMessageBox::warning(this, tr("导出失败"), tr("无法创建结果目录：%1").arg(outputDir));
        return;
    }

    const QString defaultPath = dir.filePath(QString("manual_export_%1.txt").arg(QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss")));
    const QString path = QFileDialog::getSaveFileName(this, tr("导出结果为 txt"), defaultPath, tr("文本文件 (*.txt)"));
    if (path.isEmpty())
    {
        return;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        QMessageBox::warning(this, tr("导出失败"), tr("无法写入文件：%1").arg(path));
        return;
    }

    QTextStream out(&file);
    out << "导出时间: " << QDateTime::currentDateTime().toString(Qt::ISODate) << '\n';
    out << "结果目录: " << outputDir << "\n\n";
    out << "==== 训练日志 ====\n";
    out << (m_trainingLogEdit != nullptr ? m_trainingLogEdit->toPlainText() : QString()) << "\n\n";
    out << "==== 检测日志 ====\n";
    out << (m_inferenceOutputEdit != nullptr ? m_inferenceOutputEdit->toPlainText() : QString()) << '\n';
    file.close();

    QMessageBox::information(this, tr("导出成功"), tr("结果已导出到：%1").arg(path));
}


// 向训练日志追加一行文本。
void MainWindow::appendLogLine(const QString &line)
{
    if (!line.isEmpty())
    {
        m_trainingLogEdit->appendPlainText(QString("[%1] %2").arg(QDateTime::currentDateTime().toString("hh:mm:ss"), line));
    }
}


// 检查 mysql.exe 方式的外部 MySQL 可用性。
bool MainWindow::ensureExternalMySqlReady()
{
    if (m_externalMySqlReady)
    {
        return true;
    }

    const QStringList bootstrapStatements = {
        QString("CREATE DATABASE IF NOT EXISTS %1 DEFAULT CHARACTER SET utf8mb4").arg(QString::fromLatin1(kMySqlDatabase))};
    QString errorMessage;
    if (!runMySqlStatements(bootstrapStatements, QString(), &errorMessage))
    {
        appendLogLine(QString("[db] mysql client bootstrap failed: %1").arg(errorMessage));
        return false;
    }

    const QStringList schemaStatements = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS train ("
            "id INT PRIMARY KEY AUTO_INCREMENT,"
            "result TEXT NOT NULL,"
            "time DATETIME NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS test ("
            "id INT PRIMARY KEY AUTO_INCREMENT,"
            "result TEXT NOT NULL,"
            "time DATETIME NOT NULL)")};
    if (!runMySqlStatements(schemaStatements, QString::fromLatin1(kMySqlDatabase), &errorMessage))
    {
        appendLogLine(QString("[db] mysql client init schema failed: %1").arg(errorMessage));
        return false;
    }

    m_externalMySqlReady = true;
    appendLogLine("[db] mysql client fallback ready.");
    return true;
}


// 保存训练结果记录。
bool MainWindow::saveTrainingRecord(const QString &status, const QString &message, const QString &modelPath)
{
    const QString resultText = buildCompactTrainResult(m_trainingLogEdit, status, message, modelPath);

    appendLogLine("[db] training record: mysql-only mode, try mysql client save...");
    if (!ensureExternalMySqlReady())
    {
        appendLogLine("[db] training record failed: mysql is not ready. No sqlite/qt fallback in mysql-only mode.");
        appendResultText("training", resultText + " | db=failed_mysql_unavailable");
        return false;
    }

    if (!saveTrainingRecordViaExternalMySql(status, message, modelPath))
    {
        appendLogLine("[db] training record failed: mysql insert failed. No sqlite/qt fallback in mysql-only mode.");
        appendResultText("training", resultText + " | db=failed_mysql_insert");
        return false;
    }

    appendLogLine("[db] training record saved via mysql client.");
    appendResultText("training", resultText + " | db=mysql_cli");
    return true;
}


// 保存推理检测结果记录。
bool MainWindow::saveDetectionRecord(const QString &status, const QString &message, const QString &modelPath, const QString &imagePath, int boxCount, const QString &resultJson)
{
    const QString resultText = QString("status=%1 | message=%2 | image=%3 | model=%4 | box_count=%5 | result_json=%6")
                                   .arg(status,
                                        message,
                                        imagePath,
                                        modelPath,
                                        QString::number(boxCount),
                                        resultJson);

    appendLogLine("[db] detection record: mysql-only mode, try mysql client save...");
    if (!ensureExternalMySqlReady())
    {
        appendLogLine("[db] detection record failed: mysql is not ready. No sqlite/qt fallback in mysql-only mode.");
        appendResultText("detection", resultText + " | db=failed_mysql_unavailable");
        return false;
    }

    if (!saveDetectionRecordViaExternalMySql(status, message, modelPath, imagePath, boxCount, resultJson))
    {
        appendLogLine("[db] detection record failed: mysql insert failed. No sqlite/qt fallback in mysql-only mode.");
        appendResultText("detection", resultText + " | db=failed_mysql_insert");
        return false;
    }

    appendLogLine("[db] detection record saved via mysql client.");
    appendResultText("detection", resultText + " | db=mysql_cli");
    return true;
}


// 通过 mysql.exe 写入训练记录。
bool MainWindow::saveTrainingRecordViaExternalMySql(const QString &status, const QString &message, const QString &modelPath)
{
    if (!ensureExternalMySqlReady())
    {
        return false;
    }

    const QString resultText = buildCompactTrainResult(m_trainingLogEdit, status, message, modelPath);
    const QString statement = QString(
                                  "INSERT INTO train "
                                  "(result, time) "
                                  "VALUES (%1, %2)")
                                  .arg(sqlStringLiteral(resultText),
                                       sqlStringLiteral(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss")));

    QString errorMessage;
    if (!runMySqlStatements(QStringList() << statement, QString::fromLatin1(kMySqlDatabase), &errorMessage))
    {
        appendLogLine(QString("[db] mysql client insert training failed: %1").arg(errorMessage));
        return false;
    }
    return true;
}


// 通过 mysql.exe 写入推理记录。
bool MainWindow::saveDetectionRecordViaExternalMySql(const QString &status, const QString &message, const QString &modelPath, const QString &imagePath, int boxCount, const QString &resultJson)
{
    if (!ensureExternalMySqlReady())
    {
        return false;
    }

    const QString resultText = QString("status=%1 | message=%2 | image=%3 | model=%4 | box_count=%5 | result_json=%6")
                                   .arg(status,
                                        message,
                                        imagePath,
                                        modelPath,
                                        QString::number(boxCount),
                                        resultJson);
    const QString statement = QString(
                                  "INSERT INTO test "
                                  "(result, time) "
                                  "VALUES (%1, %2)")
                                  .arg(sqlStringLiteral(resultText),
                                       sqlStringLiteral(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss")));

    QString errorMessage;
    if (!runMySqlStatements(QStringList() << statement, QString::fromLatin1(kMySqlDatabase), &errorMessage))
    {
        appendLogLine(QString("[db] mysql client insert detection failed: %1").arg(errorMessage));
        return false;
    }
    return true;
}


// 将结果摘要追加到按日期命名的 txt 文件。
bool MainWindow::appendResultText(const QString &recordType, const QString &content)
{
    const QString outputDir = resultOutputDirectory();
    QDir dir(outputDir);
    if (!dir.exists() && !dir.mkpath("."))
    {
        appendLogLine(QString("[txt] create dir failed: %1").arg(outputDir));
        return false;
    }

    const QString filePath = dir.filePath(QString("%1_%2.txt")
                                              .arg(recordType, QDate::currentDate().toString("yyyyMMdd")));
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
        appendLogLine(QString("[txt] open failed: %1").arg(filePath));
        return false;
    }

    QTextStream out(&file);
    out << '[' << QDateTime::currentDateTime().toString(Qt::ISODate) << "] " << content << '\n';
    return true;
}


// 获取结果 txt 和数据库脚本默认输出目录。
QString MainWindow::resultOutputDirectory() const
{
    if (m_resultOutputDirEdit != nullptr)
    {
        const QString configured = m_resultOutputDirEdit->text().trimmed();
        if (!configured.isEmpty())
        {
            return QDir::cleanPath(configured);
        }
    }
    return QDir(QCoreApplication::applicationDirPath()).filePath("results");
}


// 在常见相对路径中定位记录保存脚本。
QString MainWindow::defaultRecordScriptPath() const
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath("scripts/save_record.py"),
        QDir(appDir).filePath("../scripts/save_record.py"),
        QDir(appDir).filePath("../../scripts/save_record.py"),
        QDir(appDir).filePath("../../../scripts/save_record.py")};
    for (const QString &candidate : candidates)
    {
        const QString clean = QDir::cleanPath(candidate);
        if (QFileInfo::exists(clean))
        {
            return clean;
        }
    }
    return QDir::cleanPath(candidates.first());
}


// 查找 mysql.exe 客户端路径。
QString MainWindow::mysqlClientExecutable() const
{
    const QString fromPath = QStandardPaths::findExecutable("mysql");
    if (!fromPath.isEmpty())
    {
        return QDir::cleanPath(fromPath);
    }

    const QStringList candidates = {
        QStringLiteral("C:/Program Files/MySQL/MySQL Server 8.0/bin/mysql.exe"),
        QStringLiteral("C:/Program Files/MySQL/MySQL Server 8.4/bin/mysql.exe"),
        QStringLiteral("C:/Program Files/MySQL/MySQL Workbench 8.0 CE/mysql.exe")};
    for (const QString &candidate : candidates)
    {
        if (QFileInfo::exists(candidate))
        {
            return QDir::cleanPath(candidate);
        }
    }
    return QString();
}


// 转义字符串并生成 SQL 字符串字面量。
QString MainWindow::sqlStringLiteral(const QString &value) const
{
    QString escaped = value;
    escaped.replace('\\', QStringLiteral("\\\\"));
    escaped.replace('\'', QStringLiteral("''"));
    return QString("'%1'").arg(escaped);
}


// 启动 mysql.exe 并执行一组 SQL 语句。
bool MainWindow::runMySqlStatements(const QStringList &statements, const QString &databaseName, QString *errorMessage) const
{
    const QString mysqlExe = mysqlClientExecutable();
    if (mysqlExe.isEmpty())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("未找到 mysql.exe 客户端。");
        }
        return false;
    }

    QProcess process;
    QStringList arguments = {
        "--protocol=TCP",
        "--default-character-set=utf8mb4",
        "-h",
        QString::fromLatin1(kMySqlHost),
        "-P",
        QString::number(kMySqlPort),
        "-u",
        QString::fromLatin1(kMySqlUser),
        QString("-p%1").arg(QString::fromLatin1(kMySqlPassword))};
    if (!databaseName.isEmpty())
    {
        arguments << "-D" << databaseName;
    }

    process.setProgram(mysqlExe);
    process.setArguments(arguments);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start();
    if (!process.waitForStarted(3000))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = process.errorString();
        }
        return false;
    }

    QByteArray sql;
    for (const QString &statement : statements)
    {
        sql += statement.toUtf8();
        sql += ";\n";
    }
    process.write(sql);
    process.closeWriteChannel();
    if (!process.waitForFinished(10000))
    {
        process.kill();
        if (errorMessage != nullptr)
        {
            *errorMessage = tr("mysql.exe 执行超时。");
        }
        return false;
    }

    const QString stderrText = QString::fromUtf8(process.readAllStandardError()).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = stderrText.isEmpty() ? tr("mysql.exe 执行失败。") : stderrText;
        }
        return false;
    }
    return true;
}

// 通用路径工具：获取当前图片路径和导出用相对文件名。

// 获取当前图片路径。
QString MainWindow::currentImagePath() const
{
    if (m_currentImageIndex < 0 || m_currentImageIndex >= m_imageFiles.size())
    {
        return QString();
    }
    return m_imageFiles.at(m_currentImageIndex);
}


// 获取导出时使用的图片文件名。
QString MainWindow::relativeImageName(const QString &path) const
{
    return QFileInfo(path).fileName();
}
