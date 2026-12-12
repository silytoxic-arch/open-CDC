#include "gui/ProjectEditor.h"
#include "gui/ColumnSizing.h"

#include "core/PathUtil.h"
#include "engine/FileList.h"
#include "frontend/Frontend.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace opencdc::gui {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
QString qs(const std::filesystem::path& p) { return QString::fromStdString(toUtf8(p)); }
std::filesystem::path toPath(const QString& s) { return fromUtf8(s.toStdString()).lexically_normal(); }

QPushButton* button(const QString& text, QWidget* parent) {
    auto* b = new QPushButton(text, parent);
    b->setAutoDefault(false);
    return b;
}

/// A widget with `content` on the left and a column of buttons on the right.
QWidget* withButtons(QWidget* content, const std::vector<QPushButton*>& buttons, QWidget* parent) {
    auto* w = new QWidget(parent);
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->addWidget(content, 1);
    auto* v = new QVBoxLayout;
    for (auto* b : buttons)
        v->addWidget(b);
    v->addStretch(1);
    h->addLayout(v);
    return w;
}

QTableWidget* makeTable(const QStringList& headers, QWidget* parent) {
    auto* t = new QTableWidget(0, static_cast<int>(headers.size()), parent);
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->setVisible(false);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    return t;
}

int selectedRow(QTableWidget* t) {
    const auto rows = t->selectionModel() ? t->selectionModel()->selectedRows() : QModelIndexList{};
    return rows.isEmpty() ? t->currentRow() : rows.first().row();
}

void setRow(QTableWidget* t, int row, const QString& a, const QString& b) {
    t->setItem(row, 0, new QTableWidgetItem(a));
    t->setItem(row, 1, new QTableWidgetItem(b));
}

QString cell(const QTableWidget* t, int row, int col) {
    const auto* item = t->item(row, col);
    return item ? item->text() : QString();
}

constexpr int kSourcePathRole = Qt::UserRole;

QString sourcePath(const QTableWidget* table, int row) {
    const auto* item = table->item(row, 0);
    return item ? item->data(kSourcePathRole).toString() : QString();
}

QString sourceFolder(const QFileInfo& info, const QString& projectRoot) {
    const auto folder = info.path();
    if (!projectRoot.isEmpty() && info.isAbsolute()) {
        const auto relative = QDir(projectRoot).relativeFilePath(folder);
        if (QDir::isRelativePath(relative) && relative != QStringLiteral("..") &&
            !relative.startsWith(QStringLiteral("../")))
            return QDir::toNativeSeparators(relative);
    }
    return QDir::toNativeSeparators(folder);
}

void insertSource(QTableWidget* table, int row, const QString& path, const QString& library, const QString& projectRoot) {
    const QFileInfo info(path);
    const auto fullPath = QDir::toNativeSeparators(path);
    auto* file = new QTableWidgetItem(info.fileName());
    file->setData(kSourcePathRole, path);
    file->setToolTip(fullPath);
    file->setFlags(file->flags() & ~Qt::ItemIsEditable);
    auto* folder = new QTableWidgetItem(sourceFolder(info, projectRoot));
    folder->setToolTip(fullPath);
    folder->setFlags(folder->flags() & ~Qt::ItemIsEditable);

    table->insertRow(row);
    table->setItem(row, 0, file);
    auto* libraryItem = new QTableWidgetItem(library);
    if (library.isEmpty() && engine::isFileList(toPath(path)))
        libraryItem->setFlags(libraryItem->flags() & ~Qt::ItemIsEditable);
    table->setItem(row, 1, libraryItem);
    table->setItem(row, 2, folder);
    constexpr int maxAutomaticNameWidth = 300;
    const int nameWidth = std::min(table->fontMetrics().horizontalAdvance(file->text()) + 24, maxAutomaticNameWidth);
    if (nameWidth > table->columnWidth(0))
        table->setColumnWidth(0, nameWidth);
}

std::vector<std::filesystem::path> listPaths(const QListWidget* list) {
    std::vector<std::filesystem::path> out;
    for (int i = 0; i < list->count(); ++i)
        out.push_back(toPath(list->item(i)->text()));
    return out;
}

} // namespace

ProjectEditor::ProjectEditor(const engine::ProjectConfig& config, const QString& baseDir, QWidget* parent)
    : QDialog(parent),
      original_(config),
      baseDir_(baseDir),
      sourceRoot_(qs(config.projectFile.empty() ? config.importedFrom.parent_path() : config.projectDirectory())),
      name_(new QLineEdit(qs(config.name), this)),
      top_(new QLineEdit(qs(config.top), this)),
      language_(new QComboBox(this)),
      constraintDialect_(new QComboBox(this)),
      sources_(makeTable({tr("File"), tr("VHDL library"), tr("Folder")}, this)),
      includeDirs_(nullptr),
      defines_(makeTable({tr("Macro"), tr("Value")}, this)),
      parameters_(makeTable({tr("Parameter / generic"), tr("Value (HDL syntax)")}, this)),
      constraints_(makeTable({tr("File"), tr("Scoped to module (read_xdc -ref)")}, this)),
      waivers_(nullptr),
      vivadoReports_(nullptr),
      tclSourceDirs_(nullptr),
      unknownClock_(new QComboBox(this)),
      minStages_(new QSpinBox(this)),
      reconvDepth_(new QSpinBox(this)),
      unknownModules_(new QComboBox(this)) {
    setWindowTitle(tr("Project Settings"));
    resize(820, 560);

    language_->setObjectName(QStringLiteral("projectLanguage"));
    language_->addItem(tr("Automatic (from source files)"));
    for (auto lang : {frontend::LanguageStd::Verilog2001, frontend::LanguageStd::Verilog2005,
                      frontend::LanguageStd::SystemVerilog2017})
        language_->addItem(QString::fromLatin1(frontend::toString(lang).data()), static_cast<int>(lang));
    language_->setCurrentIndex(config.automaticLanguage ? 0 : language_->findData(static_cast<int>(config.language)));
    top_->setPlaceholderText(tr("inferred when empty"));

    auto* tabs = new QTabWidget(this);

    // General
    auto* general = new QWidget(tabs);
    auto* form = new QFormLayout(general);
    form->addRow(tr("Name:"), name_);
    form->addRow(tr("Top module / entity:"), top_);
    form->addRow(tr("Verilog standard:"), language_);
    constraintDialect_->setObjectName(QStringLiteral("constraintDialect"));
    constraintDialect_->addItem(tr("Automatic"), static_cast<int>(engine::ConstraintDialect::Auto));
    constraintDialect_->addItem(tr("Quartus SDC"), static_cast<int>(engine::ConstraintDialect::Quartus));
    constraintDialect_->setCurrentIndex(constraintDialect_->findData(static_cast<int>(config.constraintDialect)));
    form->addRow(tr("Constraint dialect:"), constraintDialect_);
    unknownClock_->addItem(tr("Report (flag for review)"), static_cast<int>(engine::UnknownClockPolicy::Report));
    unknownClock_->addItem(tr("Assume asynchronous"), static_cast<int>(engine::UnknownClockPolicy::AssumeAsync));
    unknownClock_->addItem(tr("Assume synchronous"), static_cast<int>(engine::UnknownClockPolicy::AssumeSync));
    unknownClock_->setCurrentIndex(unknownClock_->findData(static_cast<int>(config.options.unknownClockRelation)));
    minStages_->setRange(1, 8);
    minStages_->setValue(static_cast<int>(config.options.minSyncStages));
    reconvDepth_->setRange(0, 8);
    reconvDepth_->setValue(static_cast<int>(config.options.reconvergenceDepth));
    form->addRow(tr("Unknown clock relation:"), unknownClock_);
    form->addRow(tr("Minimum synchronizer stages:"), minStages_);
    form->addRow(tr("Reconvergence depth:"), reconvDepth_);
    expiryWarn_ = new QSpinBox(this);
    expiryWarn_->setRange(0, 3650);
    expiryWarn_->setSuffix(tr(" days"));
    expiryWarn_->setSpecialValueText(tr("never"));
    expiryWarn_->setValue(static_cast<int>(config.options.waiverExpiryWarningDays));
    expiryWarn_->setToolTip(tr("Waivers whose expiry date is this close are reported (WAIVER-EXPIRING)"));
    form->addRow(tr("Warn before waivers expire:"), expiryWarn_);
    unknownModules_->addItem(tr("Error (stop the analysis)"), false);
    unknownModules_->addItem(tr("Black box (analyze the rest of the design)"), true);
    unknownModules_->setCurrentIndex(config.options.blackBoxUnknownModules ? 1 : 0);
    unknownModules_->setToolTip(tr("Modules defined nowhere, e.g. vendor IP cores whose generated HDL is not in "
                                   "the sources"));
    form->addRow(tr("Unknown modules:"), unknownModules_);
    tabs->addTab(general, tr("General"));

    // Sources
    makeResizable(sources_->horizontalHeader());
    sources_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    sources_->setTextElideMode(Qt::ElideMiddle);
    sources_->setColumnWidth(0, 250);
    sources_->setColumnWidth(1, 135);
    sources_->horizontalHeaderItem(2)->setToolTip(tr("Folders inside the project are relative to the project directory."));
    if (config.fileListInputs) {
        for (const auto& source : config.fileListInputs->sources)
            insertSource(sources_, sources_->rowCount(), qs(source.file), qs(source.library), sourceRoot_);
    } else {
        for (std::size_t i = 0; i < config.sources.size(); ++i) {
            insertSource(sources_, sources_->rowCount(), qs(config.sources[i]),
                         i < config.sourceLibraries.size() ? qs(config.sourceLibraries[i]) : QString(), sourceRoot_);
        }
    }
    auto* addSrc = button(tr("Add..."), this);
    auto* rmSrc = button(tr("Remove"), this);
    auto* upSrc = button(tr("Up"), this);
    auto* downSrc = button(tr("Down"), this);
    connect(addSrc, &QPushButton::clicked, this, [this] {
        addSources(QFileDialog::getOpenFileNames(
            this, tr("Add project sources"), baseDir_,
            tr("HDL sources, file lists and Vivado IP (*.v *.vh *.sv *.svh *.vhd *.vhdl *.f *.F *.xci *.xcix *.bd);;"
               "Verilog file lists (*.f *.F);;All files (*)")));
    });
    connect(rmSrc, &QPushButton::clicked, this, [this] { removeSource(selectedRow(sources_)); });
    connect(upSrc, &QPushButton::clicked, this, [this] { moveSource(selectedRow(sources_), -1); });
    connect(downSrc, &QPushButton::clicked, this, [this] { moveSource(selectedRow(sources_), +1); });
    auto* srcPage = new QWidget(tabs);
    auto* srcLayout = new QVBoxLayout(srcPage);
    srcLayout->addWidget(withButtons(sources_, {addSrc, rmSrc, upSrc, downSrc}, srcPage), 3);
    auto* fullPath = new QLineEdit(srcPage);
    fullPath->setObjectName(QStringLiteral("selectedSourcePath"));
    fullPath->setReadOnly(true);
    fullPath->setPlaceholderText(tr("Select a source file"));
    auto* pathLabel = new QLabel(tr("Full path:"), srcPage);
    pathLabel->setBuddy(fullPath);
    auto* pathLayout = new QHBoxLayout;
    pathLayout->addWidget(pathLabel);
    pathLayout->addWidget(fullPath, 1);
    srcLayout->addLayout(pathLayout);
    connect(sources_, &QTableWidget::currentCellChanged, fullPath, [this, fullPath](int row, int, int, int) {
        const auto path = QDir::toNativeSeparators(sourcePath(sources_, row));
        fullPath->setText(path);
        fullPath->setToolTip(path);
        fullPath->setCursorPosition(0);
    });
    if (sources_->rowCount())
        sources_->setCurrentCell(0, 0);
    auto* hint = new QLabel(tr("Verilog sources and .f file lists are read in order. The library column applies to "
                               "VHDL files (empty = work)."),
                            srcPage);
    hint->setWordWrap(true);
    srcLayout->addWidget(hint);
    ipRepos_ = makePathList(config.ipRepositories);
    auto* addRepo = button(tr("Add..."), this);
    auto* rmRepo = button(tr("Remove"), this);
    connect(addRepo, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Add IP repository"), baseDir_);
        if (!dir.isEmpty())
            addIpRepository(dir);
    });
    connect(rmRepo, &QPushButton::clicked, this, [this] { delete ipRepos_->currentItem(); });
    srcLayout->addWidget(new QLabel(tr("IP repositories (Vivado ip_repo_paths: an IP given as .xci that OpenCDC "
                                       "does not model is taken from its component.xml and HDL):"),
                                    srcPage));
    srcLayout->addWidget(withButtons(ipRepos_, {addRepo, rmRepo}, srcPage), 1);
    vivadoIpClocks_ = makePathList(config.vivadoIpClockConfigs);
    auto* addIpClock = button(tr("Add..."), this);
    auto* rmIpClock = button(tr("Remove"), this);
    connect(addIpClock, &QPushButton::clicked, this, [this] {
        addPathItems(vivadoIpClocks_, QFileDialog::getOpenFileNames(this,
            tr("Add Vivado PCIe IP clock configurations"), baseDir_, tr("Vivado Tcl configurations (*.tcl)")));
    });
    connect(rmIpClock, &QPushButton::clicked, this, [this] { delete vivadoIpClocks_->currentItem(); });
    srcLayout->addWidget(new QLabel(tr("Vivado PCIe IP clock configurations"), srcPage));
    srcLayout->addWidget(withButtons(vivadoIpClocks_, {addIpClock, rmIpClock}, srcPage), 1);
    tabs->addTab(srcPage, tr("Sources"));

    // Constraints and waivers
    for (std::size_t i = 0; i < config.constraints.size(); ++i) {
        const int row = constraints_->rowCount();
        constraints_->insertRow(row);
        setRow(constraints_, row, qs(config.constraints[i]),
               i < config.constraintScopes.size() ? qs(config.constraintScopes[i]) : QString());
        constraints_->item(row, 0)->setFlags(constraints_->item(row, 0)->flags() & ~Qt::ItemIsEditable);
    }
    constraints_->setToolTip(tr("A module in the second column makes the file a scoped constraint file: it is run "
                                "once in every instance of the module, with names relative to the instance (as "
                                "Vivado's read_xdc -ref / SCOPED_TO_REF). Leave it empty for a plain file."));
    makeResizable(constraints_->horizontalHeader());
    fitColumns(constraints_, 700);
    waivers_ = makePathList(config.waivers);
    auto* addCon = button(tr("Add..."), this);
    auto* rmCon = button(tr("Remove"), this);
    connect(addCon, &QPushButton::clicked, this, [this] {
        addConstraints(QFileDialog::getOpenFileNames(this, tr("Add constraints"), baseDir_,
                                                     tr("Constraints (*.sdc *.xdc *.tcl *.ldc);;All files (*)")));
    });
    connect(rmCon, &QPushButton::clicked, this, [this] { removeConstraint(selectedRow(constraints_)); });
    auto* addWv = button(tr("Add..."), this);
    auto* rmWv = button(tr("Remove"), this);
    connect(addWv, &QPushButton::clicked, this, [this] {
        addWaivers(QFileDialog::getOpenFileNames(this, tr("Add waiver files"), baseDir_,
                                                 tr("Waivers (*.json);;All files (*)")));
    });
    connect(rmWv, &QPushButton::clicked, this, [this] { delete waivers_->currentItem(); });
    vivadoReports_ = makePathList(config.vivadoClockReports);
    auto* addViv = button(tr("Add..."), this);
    auto* rmViv = button(tr("Remove"), this);
    connect(addViv, &QPushButton::clicked, this, [this] {
        addVivadoReports(QFileDialog::getOpenFileNames(this, tr("Add Vivado clock reports"), baseDir_,
                                                       tr("Reports (*.rpt *.txt);;All files (*)")));
    });
    connect(rmViv, &QPushButton::clicked, this, [this] { delete vivadoReports_->currentItem(); });
    tclSourceDirs_ = makePathList(config.tclSourceDirs);
    auto* addTcl = button(tr("Add..."), this);
    auto* rmTcl = button(tr("Remove"), this);
    connect(addTcl, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Add Tcl source directory"), baseDir_);
        if (!dir.isEmpty())
            addTclSourceDir(dir);
    });
    connect(rmTcl, &QPushButton::clicked, this, [this] { delete tclSourceDirs_->currentItem(); });
    auto* conPage = new QWidget(tabs);
    auto* conLayout = new QVBoxLayout(conPage);
    conLayout->addWidget(new QLabel(tr("SDC / XDC constraints (a module in the second column: scoped constraints, "
                                       "run in every instance of that module):"),
                                    conPage));
    conLayout->addWidget(withButtons(constraints_, {addCon, rmCon}, conPage), 2);
    conLayout->addWidget(new QLabel(tr("Waiver files:"), conPage));
    conLayout->addWidget(withButtons(waivers_, {addWv, rmWv}, conPage), 1);
    conLayout->addWidget(new QLabel(tr("Vivado clock reports (report_clocks output, periods are cross-checked):"),
                                    conPage));
    conLayout->addWidget(withButtons(vivadoReports_, {addViv, rmViv}, conPage), 1);
    conLayout->addWidget(new QLabel(tr("Tcl source directories (relative 'source' paths in constraint scripts are "
                                       "searched here, e.g. the directory Quartus/Vivado runs them from):"),
                                    conPage));
    conLayout->addWidget(withButtons(tclSourceDirs_, {addTcl, rmTcl}, conPage), 1);
    tabs->addTab(conPage, tr("Constraints && Waivers"));

    // Preprocessor and parameters
    includeDirs_ = makePathList(config.fileListInputs ? config.fileListInputs->includeDirs : config.includeDirs);
    for (const auto& d : config.fileListInputs ? config.fileListInputs->defines : config.defines)
        setDefine(qs(d.name), d.value ? qs(*d.value) : QString(), d.value.has_value());
    for (const auto& [n, v] : config.parameters)
        setParameter(qs(n), qs(v));
    auto* addInc = button(tr("Add..."), this);
    auto* rmInc = button(tr("Remove"), this);
    connect(addInc, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Add include directory"), baseDir_);
        if (!dir.isEmpty())
            addIncludeDir(dir);
    });
    connect(rmInc, &QPushButton::clicked, this, [this] { delete includeDirs_->currentItem(); });
    auto* addDef = button(tr("Add"), this);
    auto* rmDef = button(tr("Remove"), this);
    connect(addDef, &QPushButton::clicked, this, [this] {
        defines_->insertRow(defines_->rowCount());
        setRow(defines_, defines_->rowCount() - 1, QStringLiteral("NAME"), QString());
        defines_->editItem(defines_->item(defines_->rowCount() - 1, 0));
    });
    connect(rmDef, &QPushButton::clicked, this, [this] {
        if (const int r = selectedRow(defines_); r >= 0)
            defines_->removeRow(r);
    });
    auto* addPar = button(tr("Add"), this);
    auto* rmPar = button(tr("Remove"), this);
    connect(addPar, &QPushButton::clicked, this, [this] {
        parameters_->insertRow(parameters_->rowCount());
        setRow(parameters_, parameters_->rowCount() - 1, QStringLiteral("NAME"), QStringLiteral("0"));
        parameters_->editItem(parameters_->item(parameters_->rowCount() - 1, 0));
    });
    connect(rmPar, &QPushButton::clicked, this, [this] {
        if (const int r = selectedRow(parameters_); r >= 0)
            parameters_->removeRow(r);
    });
    auto* ppPage = new QWidget(tabs);
    auto* ppLayout = new QVBoxLayout(ppPage);
    ppLayout->addWidget(new QLabel(tr("Top-level parameter / generic overrides:"), ppPage));
    ppLayout->addWidget(withButtons(parameters_, {addPar, rmPar}, ppPage), 1);
    ppLayout->addWidget(new QLabel(tr("Verilog include directories:"), ppPage));
    ppLayout->addWidget(withButtons(includeDirs_, {addInc, rmInc}, ppPage), 1);
    ppLayout->addWidget(new QLabel(tr("Verilog defines (an empty value defines the macro without a value):"),
                                   ppPage));
    ppLayout->addWidget(withButtons(defines_, {addDef, rmDef}, ppPage), 1);
    tabs->addTab(ppPage, tr("Parameters && Defines"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &ProjectEditor::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs, 1);
    layout->addWidget(buttons);
}

QListWidget* ProjectEditor::makePathList(const std::vector<std::filesystem::path>& paths) {
    auto* list = new QListWidget(this);
    for (const auto& p : paths)
        list->addItem(qs(p));
    return list;
}

void ProjectEditor::addPathItems(QListWidget* list, const QStringList& paths) {
    for (const auto& p : paths) {
        const QString norm = qs(toPath(p));
        if (list->findItems(norm, Qt::MatchExactly).isEmpty())
            list->addItem(norm);
    }
}

void ProjectEditor::addSources(const QStringList& files) {
    const int firstAdded = sources_->rowCount();
    for (const auto& f : files) {
        const QString norm = qs(toPath(f));
        bool present = false;
        for (int r = 0; r < sources_->rowCount() && !present; ++r)
            present = sourcePath(sources_, r) == norm;
        if (present)
            continue;
        insertSource(sources_, sources_->rowCount(), norm, QString(), sourceRoot_);
    }
    if (firstAdded < sources_->rowCount()) {
        sources_->setCurrentCell(firstAdded, 0);
        sources_->scrollToItem(sources_->item(firstAdded, 0));
    }
}

void ProjectEditor::removeSource(int row) {
    if (row >= 0 && row < sources_->rowCount())
        sources_->removeRow(row);
}

void ProjectEditor::moveSource(int row, int delta) {
    const int to = row + delta;
    if (row < 0 || row >= sources_->rowCount() || to < 0 || to >= sources_->rowCount())
        return;
    const QString f = sourcePath(sources_, row);
    const QString l = cell(sources_, row, 1);
    sources_->removeRow(row);
    insertSource(sources_, to, f, l, sourceRoot_);
    sources_->setCurrentCell(to, 0);
}

void ProjectEditor::setSourceLibrary(int row, const QString& library) {
    if (auto* item = sources_->item(row, 1); item && item->flags().testFlag(Qt::ItemIsEditable))
        item->setText(library);
}

void ProjectEditor::addConstraints(const QStringList& files) {
    for (const auto& f : files) {
        const QString norm = qs(toPath(f));
        bool present = false;
        for (int r = 0; r < constraints_->rowCount() && !present; ++r)
            present = cell(constraints_, r, 0) == norm;
        if (present || f.isEmpty())
            continue;
        const int row = constraints_->rowCount();
        constraints_->insertRow(row);
        setRow(constraints_, row, norm, QString());
        constraints_->item(row, 0)->setFlags(constraints_->item(row, 0)->flags() & ~Qt::ItemIsEditable);
    }
}

void ProjectEditor::removeConstraint(int row) {
    if (row >= 0 && row < constraints_->rowCount())
        constraints_->removeRow(row);
}

void ProjectEditor::setConstraintScope(int row, const QString& module) {
    if (row >= 0 && row < constraints_->rowCount())
        constraints_->setItem(row, 1, new QTableWidgetItem(module));
}
void ProjectEditor::addIncludeDir(const QString& dir) { addPathItems(includeDirs_, {dir}); }
void ProjectEditor::addWaivers(const QStringList& files) { addPathItems(waivers_, files); }

void ProjectEditor::addVivadoReports(const QStringList& files) { addPathItems(vivadoReports_, files); }
void ProjectEditor::addTclSourceDir(const QString& dir) { addPathItems(tclSourceDirs_, {dir}); }

void ProjectEditor::addIpRepository(const QString& dir) { addPathItems(ipRepos_, {dir}); }

void ProjectEditor::setParameter(const QString& name, const QString& value) {
    for (int r = 0; r < parameters_->rowCount(); ++r)
        if (cell(parameters_, r, 0) == name) {
            parameters_->setItem(r, 1, new QTableWidgetItem(value));
            return;
        }
    parameters_->insertRow(parameters_->rowCount());
    setRow(parameters_, parameters_->rowCount() - 1, name, value);
}

void ProjectEditor::setWaiverExpiryWarningDays(int days) {
    expiryWarn_->setValue(days);
}

void ProjectEditor::setDefine(const QString& name, const QString& value, bool hasValue) {
    const QString v = hasValue ? value : QString();
    for (int r = 0; r < defines_->rowCount(); ++r)
        if (cell(defines_, r, 0) == name) {
            defines_->setItem(r, 1, new QTableWidgetItem(v));
            return;
        }
    defines_->insertRow(defines_->rowCount());
    setRow(defines_, defines_->rowCount() - 1, name, v);
}

engine::ProjectConfig ProjectEditor::config() const {
    // Only replace settings exposed by the editor. Vendor and language settings
    // used by the analysis can also come from the original project.
    engine::ProjectConfig c = original_;
    c.name = name_->text().trimmed().toStdString();
    c.top = top_->text().trimmed().toStdString();
    const auto language = language_->currentData();
    c.automaticLanguage = !language.isValid();
    if (!c.automaticLanguage)
        c.language = static_cast<frontend::LanguageStd>(language.toInt());
    c.constraintDialect = static_cast<engine::ConstraintDialect>(constraintDialect_->currentData().toInt());
    if (c.fileListInputs)
        std::erase_if(c.importNotes, engine::isFileListDiagnostic);
    c.fileListInputs.reset();
    c.sources.clear();
    c.sourceLibraries.clear();
    c.verilogLibraryFiles.clear();
    c.verilogLibrarySearch = {};
    for (int r = 0; r < sources_->rowCount(); ++r) {
        c.sources.push_back(toPath(sourcePath(sources_, r)));
        c.sourceLibraries.push_back(cell(sources_, r, 1).trimmed().toStdString());
    }
    c.language = c.effectiveLanguage();
    c.includeDirs = listPaths(includeDirs_);
    c.defines.clear();
    for (int r = 0; r < defines_->rowCount(); ++r) {
        const QString n = cell(defines_, r, 0).trimmed();
        if (n.isEmpty())
            continue;
        const QString v = cell(defines_, r, 1);
        c.defines.push_back({n.toStdString(), v.isEmpty() ? std::nullopt : std::optional(v.toStdString())});
    }
    c.parameters.clear();
    for (int r = 0; r < parameters_->rowCount(); ++r) {
        const QString n = cell(parameters_, r, 0).trimmed();
        if (!n.isEmpty())
            c.parameters.emplace_back(n.toStdString(), cell(parameters_, r, 1).trimmed().toStdString());
    }
    c.constraints.clear();
    c.constraintScopes.clear();
    for (int r = 0; r < constraints_->rowCount(); ++r) {
        c.constraints.push_back(toPath(cell(constraints_, r, 0)));
        c.constraintScopes.push_back(cell(constraints_, r, 1).trimmed().toStdString());
    }
    c.waivers = listPaths(waivers_);
    c.vivadoClockReports = listPaths(vivadoReports_);
    c.tclSourceDirs = listPaths(tclSourceDirs_);
    c.ipRepositories = listPaths(ipRepos_);
    c.vivadoIpClockConfigs = listPaths(vivadoIpClocks_);
    c.options.unknownClockRelation = static_cast<engine::UnknownClockPolicy>(unknownClock_->currentData().toInt());
    c.options.minSyncStages = static_cast<std::uint32_t>(minStages_->value());
    c.options.reconvergenceDepth = static_cast<std::uint32_t>(reconvDepth_->value());
    c.options.waiverExpiryWarningDays = static_cast<std::uint32_t>(expiryWarn_->value());
    c.options.blackBoxUnknownModules = unknownModules_->currentData().toBool();
    return c;
}

QString ProjectEditor::validationError() const {
    if (name_->text().trimmed().isEmpty())
        return tr("The project needs a name.");
    if (sources_->rowCount() == 0)
        return tr("The project needs at least one source file.");
    for (int r = 0; r < parameters_->rowCount(); ++r)
        if (!cell(parameters_, r, 0).trimmed().isEmpty() && cell(parameters_, r, 1).trimmed().isEmpty())
            return tr("Parameter '%1' has no value.").arg(cell(parameters_, r, 0).trimmed());
    for (int r = 0; r < constraints_->rowCount(); ++r) {
        const QString m = cell(constraints_, r, 1).trimmed();
        if (m.contains(QRegularExpression(QStringLiteral("[\\s/\\[\\]{}*?]"))))
            return tr("'%1' is not a module name (constraints %2).").arg(m, cell(constraints_, r, 0));
    }
    return {};
}

void ProjectEditor::accept() {
    if (const QString err = validationError(); !err.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), err);
        return;
    }
    QDialog::accept();
}

} // namespace opencdc::gui
