#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QSqlDatabase>
#include <QStringList>

#include "canvaswidget.h"

QT_BEGIN_NAMESPACE
namespace Ui
{
    class MainWindow;
}
QT_END_NAMESPACE

class QComboBox;
class QDockWidget;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    // 图片导入与浏览
    void importSingleImage();
    void importImageFolder();
    void showPreviousImage();
    void showNextImage();
    void showImageFromListRow(int row);

    // 标注与类别
    void applyClassConfig();
    void deleteSelectedBox();
    void clearCurrentBoxes();
    void onClassSelectionChanged(int index);
    void onCanvasSelectionChanged(int index, const AnnotationBox &box);
    void onCanvasSelectionCleared();
    void onCanvasAnnotationsChanged();

    // 数据集导出
    void exportCurrentImage();
    void exportDataset();
    void chooseOutputDirectory();

    // 训练流程
    void chooseTrainingScript();
    void choosePythonExecutable();
    void addDatasetToTrainingList();
    void removeSelectedDataset();
    void startTraining();
    void stopTraining();
    void handleTrainingStdout();
    void handleTrainingStderr();
    void handleTrainingFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleTrainingError(QProcess::ProcessError error);
    void refreshModelList();

    // 推理流程
    void chooseInferenceImage();
    void chooseInferenceFolder();
    void chooseInferenceModel();
    void chooseInferenceOutputImage();
    void chooseInferenceOutputFolder();
    void runInference();
    void handleToolStdout();
    void handleToolStderr();
    void handleToolFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleToolError(QProcess::ProcessError error);
    void showInferenceResultRow(int row);

    // 结果保存
    void chooseResultOutputDirectory();
    void exportResultsToText();

private:
    struct ExportSummary
    {
        int trainCount = 0;
        int valCount = 0;
        QString datasetDir;
        QString yamlPath;
    };

    // 界面初始化
    void buildUi();
    void connectSignals();

    // 图片导入与浏览
    void loadImages(const QStringList &paths);
    void switchToImage(int index);
    void syncCurrentAnnotationsToCache();
    void updateImageList();
    void updateNavigationState();
    void updateWindowTitle();

    // 标注与类别
    void updateSelectionInfo();
    QMap<int, QString> parseClassConfig(const QString &text, QString *errorMessage) const;

    // 数据集导出
    bool ensureExportDirectoryReady() const;
    bool confirmOverwriteIfNeeded(const QString &imageTarget, const QString &labelTarget) const;
    bool exportLabelFile(const QString &imagePath, const QList<AnnotationBox> &boxes, const QString &labelPath, QString *errorMessage) const;
    bool copyImageWithOverwrite(const QString &sourcePath, const QString &targetPath, QString *errorMessage) const;
    bool createDatasetDirectories(const QString &datasetDir, QString *errorMessage) const;
    bool writeDatasetYaml(const QString &datasetDir, QString *errorMessage) const;
    bool buildDatasetExport(const QString &datasetDir, double valRatio, bool overwriteExisting, ExportSummary *summary, QString *errorMessage) const;

    // 训练流程
    QStringList currentDatasetExportPaths() const;
    QString defaultTrainingScriptPath() const;
    QString currentTrainingDatasetArg() const;

    // 推理流程
    QString selectedModelPath() const;
    QString defaultInferenceScriptPath() const;
    void displayInferenceResult(const QJsonObject &item);

    // 结果保存
    void appendLogLine(const QString &line);
    bool ensureDatabaseReady();
    bool ensureExternalMySqlReady();
    bool saveTrainingRecord(const QString &status, const QString &message, const QString &modelPath);
    bool saveDetectionRecord(const QString &status, const QString &message, const QString &modelPath, const QString &imagePath, int boxCount, const QString &resultJson);
    bool saveTrainingRecordViaExternalMySql(const QString &status, const QString &message, const QString &modelPath);
    bool saveDetectionRecordViaExternalMySql(const QString &status, const QString &message, const QString &modelPath, const QString &imagePath, int boxCount, const QString &resultJson);
    bool saveRecordViaPython(const QString &tableName,
                             const QString &resultText,
                             QString *detailMessage = nullptr,
                             QString *targetDbPath = nullptr);
    bool appendResultText(const QString &recordType, const QString &content);
    QString resultOutputDirectory() const;
    QString mysqlClientExecutable() const;
    QString sqlStringLiteral(const QString &value) const;
    bool runMySqlStatements(const QStringList &statements, const QString &databaseName, QString *errorMessage) const;

    // 通用路径工具
    QString defaultRecordScriptPath() const;
    QString currentImagePath() const;
    QString relativeImageName(const QString &path) const;

    Ui::MainWindow *ui = nullptr;

    // 标注界面控件
    CanvasWidget *m_canvas = nullptr;
    QDockWidget *m_sideDock = nullptr;
    QListWidget *m_imageListWidget = nullptr;
    QLineEdit *m_classConfigEdit = nullptr;
    QComboBox *m_classCombo = nullptr;
    QPushButton *m_applyClassButton = nullptr;
    QLabel *m_selectionInfoLabel = nullptr;
    QLineEdit *m_outputDirEdit = nullptr;
    QLineEdit *m_datasetNameEdit = nullptr;
    QDoubleSpinBox *m_valRatioSpin = nullptr;
    QPushButton *m_prevButton = nullptr;
    QPushButton *m_nextButton = nullptr;
    QPushButton *m_exportButton = nullptr;
    QPushButton *m_exportDatasetButton = nullptr;
    QPushButton *m_deleteButton = nullptr;
    QPushButton *m_clearButton = nullptr;

    // 训练与推理控件
    QLineEdit *m_pythonPathEdit = nullptr;
    QLineEdit *m_resultOutputDirEdit = nullptr;
    QLineEdit *m_trainingScriptEdit = nullptr;
    QListWidget *m_datasetListWidget = nullptr;
    QSpinBox *m_epochSpin = nullptr;
    QSpinBox *m_batchSpin = nullptr;
    QDoubleSpinBox *m_lrSpin = nullptr;
    QLineEdit *m_modelEdit = nullptr;
    QLineEdit *m_projectNameEdit = nullptr;
    QComboBox *m_quantizationCombo = nullptr;
    QPushButton *m_startTrainingButton = nullptr;
    QPushButton *m_stopTrainingButton = nullptr;
    QPushButton *m_exportResultsButton = nullptr;
    QPlainTextEdit *m_trainingLogEdit = nullptr;
    QListWidget *m_modelListWidget = nullptr;
    QPushButton *m_refreshModelsButton = nullptr;
    QLineEdit *m_inferenceImageEdit = nullptr;
    QLineEdit *m_inferenceOutputEditPath = nullptr;
    QLineEdit *m_inferenceModelEdit = nullptr;
    QPushButton *m_runInferenceButton = nullptr;
    QListWidget *m_inferenceResultListWidget = nullptr;
    QPlainTextEdit *m_inferenceOutputEdit = nullptr;

    // 图片和标注缓存
    QStringList m_imageFiles;
    int m_currentImageIndex = -1;
    QMap<QString, QList<AnnotationBox>> m_annotationCache;
    QMap<int, QString> m_classMap;
    bool m_syncingClassCombo = false;

    // 子进程、数据库和最近一次运行状态
    QProcess *m_trainingProcess = nullptr;
    QProcess *m_toolProcess = nullptr;
    QSqlDatabase m_database;
    QString m_lastModelPath;
    QString m_pendingToolJsonLine;
    QJsonArray m_inferenceResultItems;
    QString m_lastInferenceImagePath;
    QString m_lastInferenceModelPath;
    bool m_externalMySqlReady = false;
};

#endif // MAINWINDOW_H
