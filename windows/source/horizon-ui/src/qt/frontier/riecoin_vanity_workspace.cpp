// Tab 06 · Vanity. The page is PGN Horizon's vanity_view.cpp (lot 144, 19 Dec 2026):
// same styles, chips, device picker, pattern field, progress, results table and
// delegates. Only the engine differs: Riecoin ric1p (Bech32m) keys from
// riecoin_vanity.h, kept in locked memory until the owner exports them.
#include "riecoin_vanity_workspace.h"
#include "pgn_chart_chip.h"
#include "pgn_panel_style.h"
#include "pgn_vanity_device_picker.h"
#include "pgn_vanity_estimate.h"
#include "pgn_wallet_style.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace pgn::ui;
using namespace riecoin::vanity;

namespace {
// ---- PGN vanity_view.cpp, unchanged -------------------------------------------------
void paintVanityCheck(QPainter& painter,QRectF area,bool checked,bool enabled){
 painter.save();painter.setRenderHint(QPainter::Antialiasing);painter.setPen(QPen(enabled?QColor("#4d9898"):QColor("#35535b"),1));painter.setBrush(checked?QColor("#247f70"):QColor("#08242d"));painter.drawRoundedRect(area,3,3);
 if(checked){QPainterPath tick;tick.moveTo(area.left()+3,area.center().y());tick.lineTo(area.left()+6,area.bottom()-3);tick.lineTo(area.right()-2,area.top()+3);painter.setPen(QPen(QColor("#effff7"),1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));painter.drawPath(tick);}
 painter.restore();
}
class VanityCheckDelegate final:public QStyledItemDelegate {
public:
 explicit VanityCheckDelegate(QObject* parent):QStyledItemDelegate(parent){}
 void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
  QStyleOptionViewItem background(option);initStyleOption(&background,index);background.features&=~QStyleOptionViewItem::HasCheckIndicator;background.text.clear();option.widget->style()->drawControl(QStyle::CE_ItemViewItem,&background,painter,option.widget);
  paintVanityCheck(*painter,QRectF(option.rect.center().x()-7,option.rect.center().y()-7,14,14),index.data(Qt::CheckStateRole).toInt()==Qt::Checked,option.state&QStyle::State_Enabled);
 }
 bool editorEvent(QEvent* event,QAbstractItemModel* model,const QStyleOptionViewItem& option,const QModelIndex& index)override{
  bool toggle=false;if(event->type()==QEvent::MouseButtonRelease){const auto* mouse=static_cast<QMouseEvent*>(event);toggle=mouse->button()==Qt::LeftButton&&option.rect.contains(mouse->position().toPoint());}
  else if(event->type()==QEvent::KeyPress)toggle=static_cast<QKeyEvent*>(event)->key()==Qt::Key_Space;
  if(!toggle||!(index.flags()&Qt::ItemIsEnabled)||!(index.flags()&Qt::ItemIsUserCheckable))return false;
  return model->setData(index,index.data(Qt::CheckStateRole).toInt()==Qt::Checked?Qt::Unchecked:Qt::Checked,Qt::CheckStateRole);
 }
};
// The saved address with what was asked for in the accent: the network prefix
// is quiet, the chosen start and end stand out.
class VanityAddressDelegate final:public QStyledItemDelegate {
public:
 enum Role {FixedLength=Qt::UserRole+10,StartLength,EndLength};
 using QStyledItemDelegate::QStyledItemDelegate;
 void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
  QStyleOptionViewItem cell(option);initStyleOption(&cell,index);const QString text=cell.text;cell.text.clear();option.widget->style()->drawControl(QStyle::CE_ItemViewItem,&cell,painter,option.widget);
  const QFontMetrics metrics(cell.font);const QRect area=option.rect.adjusted(8,0,-8,0);painter->save();painter->setFont(cell.font);
  if(metrics.horizontalAdvance(text)>area.width()){painter->setPen(QColor("#e8fffb"));painter->drawText(area,Qt::AlignVCenter|Qt::AlignLeft,metrics.elidedText(text,Qt::ElideMiddle,area.width()));painter->restore();return;}
  const int fixed=index.data(FixedLength).toInt(),start=index.data(StartLength).toInt(),end=index.data(EndLength).toInt();
  const std::pair<QString,const char*> parts[]{{text.left(fixed),"#6f9296"},{text.mid(fixed,start),"#69efc5"},{text.mid(fixed+start,text.size()-fixed-start-end),"#e8fffb"},{text.right(end),"#69efc5"}};
  int x=area.left();for(const auto& [part,colour]:parts){painter->setPen(QColor(colour));painter->drawText(QRect(x,area.top(),area.right()-x,area.height()),Qt::AlignVCenter|Qt::AlignLeft,part);x+=metrics.horizontalAdvance(part);}
  painter->restore();
 }
};
QString vanityStyle(){return dataPanelStyle()+WalletAccountStyle()+QStringLiteral(
 "QLabel#pgn-vanity-title{font:600 15px 'Segoe UI';letter-spacing:1px;color:#e8fffb;}"
 "QLabel[vanityRole=step]{font:600 13px 'Segoe UI';color:#e8fffb;} QLabel[vanityRole=status]{color:#e8fffb;}"
 "QLabel[vanityRole=quiet]{font:12px 'Segoe UI';color:#6f9296;}"
 "QFrame#pgn-vanity-prefix-field{background:#08242d;border:1px solid #286d73;border-radius:7px;}"
 "QFrame#pgn-vanity-prefix-field[focused=true]{border-color:#69efc5;}"
 "QFrame#pgn-vanity-fixed-prefix{background:transparent;border:0;}"
 "QLabel#pgn-vanity-fixed-namespace,QLabel#pgn-vanity-pattern-join{font:15px 'Segoe UI';color:#6f9296;}"
 "QLineEdit#pgn-vanity-prefix,QLineEdit#pgn-vanity-suffix{font:600 15px 'Segoe UI';color:#e8fffb;background:transparent;border:0;padding:10px 2px;}"
 "QSpinBox#pgn-vanity-count,QSpinBox#pgn-vanity-threads{background:#08242d;color:#e8fffb;border:1px solid #286d73;border-radius:7px;padding:3px 6px;}"
 "QSpinBox#pgn-vanity-count:disabled,QSpinBox#pgn-vanity-threads:disabled{color:#6f9296;border-color:#17434d;} QSpinBox QLineEdit{border:0;background:transparent;padding:0;}"
 "QLabel#pgn-vanity-found-count{color:#69efc5;font:600 13px 'Segoe UI';}"
 "QProgressBar#pgn-vanity-chance{background:#0d303a;color:#e3ffff;border:1px solid #2b6570;border-radius:5px;text-align:center;font-size:12px;font-weight:600;}"
 "QProgressBar#pgn-vanity-chance::chunk{background:#207d73;border-radius:4px;}"
 "QCheckBox{background:transparent;padding:2px;color:#c5d4dd;}"
 "QCheckBox::indicator{width:14px;height:14px;border:1px solid #65828d;border-radius:3px;background:#07111b;}"
 "QCheckBox::indicator:checked{background:#70caa4;border-color:#b2f1d4;}"
 "QCheckBox::indicator:disabled{background:#16232a;border-color:#33444d;}");}
QLabel* label(const QString& text,const char* role){auto* item=new QLabel(text);item->setProperty("vanityRole",role);item->setWordWrap(qstrcmp(role,"step")!=0);
 if(qstrcmp(role,"caption")==0)item->setStyleSheet(WalletCaptionStyle());else if(qstrcmp(role,"hint")==0)item->setStyleSheet(WalletHintStyle());return item;}
struct Segment {int id;QString text,name;};
QHBoxLayout* chips(QButtonGroup* group,std::initializer_list<Segment> choices,int checked){
 group->setExclusive(true);auto* row=new QHBoxLayout;row->setSpacing(6);
 for(const auto& choice:choices){auto* chip=new ChartChip(choice.text);chip->setObjectName(choice.name);chip->setChecked(choice.id==checked);group->addButton(chip,choice.id);row->addWidget(chip);}
 return row;
}
QLineEdit* patternInput(const char* name,const QString& placeholder,const QString& accessible,int length){
 auto* input=new QLineEdit;input->setObjectName(name);input->setAccessibleName(accessible);input->setMaxLength(length);input->setPlaceholderText(placeholder);
 auto palette=input->palette();palette.setColor(QPalette::PlaceholderText,QColor(159,196,196,120));input->setPalette(palette);return input;
}
// ---- Riecoin ------------------------------------------------------------------------
const QString FixedPrefix=QStringLiteral("ric1p");
constexpr int AddressLength=63; // ric1p + 52 data + 6 checksum symbols (Bech32m, witness v1)
int cpuThreads(){return std::max(1,std::min(32,QThread::idealThreadCount()));}
QString lowercase(QString text){for(auto& ch:text)if(ch.unicode()>='A'&&ch.unicode()<='Z')ch=QChar(ch.unicode()+('a'-'A'));return text;}
}

RiecoinVanityWorkspace::RiecoinVanityWorkspace(QWidget* parent):QWidget(parent){
 setObjectName("pgn-vanity-generator");setStyleSheet(vanityStyle());
 auto* layout=new QVBoxLayout(this);layout->setContentsMargins(20,14,20,14);layout->setSpacing(12);
 auto* heading=new QHBoxLayout;heading->setSpacing(12);auto* titles=new QVBoxLayout;titles->setSpacing(2);
 auto* title=new QLabel("VANITY ADDRESS");title->setObjectName("pgn-vanity-title");titles->addWidget(title);
 titles->addWidget(label("Choose how your mainnet address starts or ends. Horizon searches for it and keeps its private key in locked memory on this PC until you export it.","hint"));
 heading->addLayout(titles,1);layout->addLayout(heading);
 composer_=new QBoxLayout(QBoxLayout::LeftToRight);composer_->setSpacing(28);layout->addLayout(composer_);
 auto card=[this](const char* name,int stretch){auto* frame=new QFrame;frame->setObjectName(name);auto* inner=new QVBoxLayout(frame);inner->setContentsMargins(0,0,0,0);inner->setSpacing(10);composer_->addWidget(frame,stretch);return inner;};

 // Step 1, the pattern: fixed network prefix, chosen start, random middle (…), chosen end.
 auto* pattern=card("pgn-vanity-pattern-card",3);
 auto* patternHeading=new QHBoxLayout;auto* patternTitle=label("1 · Pattern","step");patternTitle->setMinimumHeight(26);patternHeading->addWidget(patternTitle);patternHeading->addStretch();
 patternModes_=new QButtonGroup(this);patternHeading->addLayout(chips(patternModes_,{{0,"Prefix","pgn-vanity-mode-prefix"},{1,"Suffix","pgn-vanity-mode-suffix"},{2,"Both","pgn-vanity-mode-both"}},0));pattern->addLayout(patternHeading);
 patternField_=new QFrame;patternField_->setObjectName("pgn-vanity-prefix-field");auto* field=new QHBoxLayout(patternField_);field->setContentsMargins(12,0,8,0);field->setSpacing(0);
 auto* fixedGroup=new QFrame;fixedGroup->setObjectName("pgn-vanity-fixed-prefix");fixedGroup->setProperty("addressPrefix",FixedPrefix);auto* fixedLayout=new QHBoxLayout(fixedGroup);fixedLayout->setContentsMargins(0,0,0,0);
 auto* fixed=new QLabel(FixedPrefix);fixed->setObjectName("pgn-vanity-fixed-namespace");fixed->setAccessibleName("Fixed mainnet network prefix ric1p");fixed->setToolTip("Every Riecoin Taproot mainnet address starts with ric1p.");fixedLayout->addWidget(fixed);field->addWidget(fixedGroup);
 prefix_=patternInput("pgn-vanity-prefix","Prefix","Characters after the fixed network prefix",52);patternTitle->setBuddy(prefix_);field->addWidget(prefix_,1);
 patternJoin_=new QLabel("…");patternJoin_->setObjectName("pgn-vanity-pattern-join");patternJoin_->setToolTip("Random characters");field->addWidget(patternJoin_);
 suffix_=patternInput("pgn-vanity-suffix","Suffix","Address ending",58);suffix_->setAlignment(Qt::AlignRight|Qt::AlignVCenter);field->addWidget(suffix_,1);pattern->addWidget(patternField_);
 preview_=label({},"quiet");preview_->setObjectName("pgn-vanity-preview");preview_->setTextFormat(Qt::RichText);pattern->addWidget(preview_);
 patternFeedback_=label({},"hint");patternFeedback_->setObjectName("pgn-vanity-pattern-feedback");patternFeedback_->setTextFormat(Qt::PlainText);pattern->addWidget(patternFeedback_);
 pattern->addStretch();
 pattern->addWidget(label("Bech32m: lowercase letters and digits except b, i, o and 1. Capitals become lowercase; the suffix includes the checksum.","quiet"));

 // Step 2, the search: devices, key type, how many addresses, then the one filled button of the page.
 auto* search=card("pgn-vanity-quantity-card",2);auto* searchTitle=label("2 · Search","step");searchTitle->setMinimumHeight(26);search->addWidget(searchTitle);
 auto* options=new QGridLayout;options->setHorizontalSpacing(12);options->setVerticalSpacing(10);options->setColumnStretch(1,1);
 options->addWidget(label("Devices","caption"),0,0);devicePicker_=new VanityDevicePicker;
 options->addWidget(devicePicker_,0,1);
 auto* cpu=devicePicker_->addDevice("cpu",QString("This PC · CPU · %1 threads").arg(cpuThreads()),VanityDevicePicker::Kind::Cpu,true,false);cpu->setObjectName("pgn-vanity-cpu-local");cpu->setToolTip("CPU workers may compete with mining work on this PC.");
 devices_.push_back({"cpu",false,cpu});
 devicePicker_->selectionChanged=[this]{
  // One engine per search: CUDA on the checked GPUs, or the CPU workers.
  static bool guard=false;if(guard)return;guard=true;
  const bool gpu=cudaSelected();for(auto& d:devices_)if(!d.gpu&&d.box->isChecked()&&gpu){QSignalBlocker block(d.box);d.box->setChecked(false);}
  devicePicker_->refresh();
  if(gpu&&keyTypes_->checkedId()!=int(KeyType::RawTr))keyTypes_->button(int(KeyType::RawTr))->setChecked(true);
  keyTypes_->button(int(KeyType::Tr))->setEnabled(!busy_&&!gpu);guard=false;showPatternReady();updateKeyActions();
 };
 options->addWidget(label("Key type","caption"),1,0);keyTypes_=new QButtonGroup(this);
 auto* types=chips(keyTypes_,{{int(KeyType::RawTr),"Fast · rawtr","pgn-vanity-type-rawtr"},{int(KeyType::Tr),"Standard · tr","pgn-vanity-type-tr"}},int(KeyType::RawTr));types->addStretch();options->addLayout(types,1,1);
 for(auto* button:keyTypes_->buttons())button->setToolTip("Both give spendable ric1p addresses. rawtr: direct output key (Riecoin Core). tr: BIP341 no-script tweak. Restore with the exact descriptor type. GPUs search rawtr only.");
 options->addWidget(label("Addresses","caption"),2,0);countChoices_=new QButtonGroup(this);
 auto* quantity=chips(countChoices_,{{1,"1","pgn-vanity-count-1"},{5,"5","pgn-vanity-count-5"},{10,"10","pgn-vanity-count-10"},{0,"Continuous","pgn-vanity-count-0"}},1);
 quantity->addSpacing(8);count_=new QSpinBox;count_->setRange(1,1000);count_->setValue(1);count_->setObjectName("pgn-vanity-count");count_->setAccessibleName("Number of addresses");count_->setToolTip("Custom quantity: 1–1,000 addresses");count_->setFixedWidth(80);quantity->addWidget(count_);quantity->addStretch();options->addLayout(quantity,2,1);
 search->addLayout(options);search->addStretch();
 connect(countChoices_,&QButtonGroup::idClicked,this,[this](int n){count_->setEnabled(n!=0&&!busy_);if(n){const QSignalBlocker block(count_);count_->setValue(n);}showPatternReady();});
 connect(count_,qOverload<int>(&QSpinBox::valueChanged),this,[this](int n){countChoices_->setExclusive(false);for(auto* button:countChoices_->buttons())button->setChecked(countChoices_->id(button)==n);countChoices_->setExclusive(true);showPatternReady();});
 auto* actions=new QHBoxLayout;actions->setSpacing(8);generate_=new QPushButton("Find addresses");generate_->setObjectName("pgn-vanity-generate");generate_->setProperty("pgn_primary",true);cancel_=new QPushButton("Stop");cancel_->setObjectName("pgn-vanity-cancel");cancel_->setToolTip("Stop the search. Addresses already found are kept.");cancel_->setEnabled(false);actions->addWidget(generate_,1);actions->addWidget(cancel_);search->addLayout(actions);

 // The search as it runs: what it does, the chance a match turned up so far, the speed.
 auto* progress=new QFrame;progress->setObjectName("pgn-vanity-progress");auto* progressLayout=new QGridLayout(progress);progressLayout->setContentsMargins(0,0,0,0);progressLayout->setHorizontalSpacing(12);progressLayout->setVerticalSpacing(6);
 state_=label("Choose the processors and the number of addresses to find.","hint");state_->setObjectName("pgn-vanity-status");progressLayout->addWidget(state_,0,0);
 batchCount_=new QLabel("0 found");batchCount_->setObjectName("pgn-vanity-found-count");progressLayout->addWidget(batchCount_,0,1,Qt::AlignRight|Qt::AlignTop);
 chance_=new QProgressBar;chance_->setObjectName("pgn-vanity-chance");chance_->setRange(0,1000);chance_->setFormat("%p% chance so far");chance_->setFixedHeight(22);chance_->setAccessibleName("Chance that the current address was found");chance_->hide();progressLayout->addWidget(chance_,1,0,1,2);
 stats_=label({},"quiet");stats_->setObjectName("pgn-vanity-stats");stats_->hide();progressLayout->addWidget(stats_,2,0,1,2);progressLayout->setColumnStretch(0,1);layout->addWidget(progress);

 // Your addresses: in locked memory on this PC, selectable for export.
 auto* paging=new QHBoxLayout;paging->setSpacing(8);paging->addWidget(label("Your addresses","step"));saved_=label({},"quiet");saved_->setWordWrap(false);paging->addWidget(saved_);paging->addStretch();layout->addLayout(paging);
 results_=new QTableWidget;results_->setObjectName("pgn-vanity-results");results_->setColumnCount(6);results_->setHorizontalHeaderLabels({"✓","Address","Pattern","Network","Created","Private key"});results_->setEditTriggers(QAbstractItemView::NoEditTriggers);results_->setSelectionBehavior(QAbstractItemView::SelectRows);results_->setAlternatingRowColors(true);results_->verticalHeader()->hide();results_->setShowGrid(false);results_->setWordWrap(false);results_->verticalHeader()->setDefaultSectionSize(34);layout->addWidget(results_,1);
 results_->setItemDelegateForColumn(0,new VanityCheckDelegate(results_));results_->setItemDelegateForColumn(1,new VanityAddressDelegate(results_));results_->horizontalHeaderItem(0)->setToolTip("Select or clear this page");results_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);results_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);results_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft|Qt::AlignVCenter);
 empty_=new QLabel("Addresses you find appear here.\nTheir private keys stay in locked memory until you export them; closing Horizon discards unexported keys.",results_->viewport());empty_->setObjectName("pgn-vanity-empty");empty_->setAlignment(Qt::AlignCenter);empty_->setWordWrap(true);
 keyActions_=new QBoxLayout(QBoxLayout::LeftToRight);keyActions_->setSpacing(8);auto* ownKeys=new QHBoxLayout;ownKeys->setSpacing(8);auto* otherKeys=new QHBoxLayout;otherKeys->setSpacing(8);
 export_=new QPushButton("Export selected…");export_->setObjectName("pgn-vanity-export-selected");export_->setToolTip("Writes one PLAINTEXT, owner-only backup per address (checksummed private descriptor and Riecoin Core import steps). Keep it offline.");
 copy_=new QPushButton("&Copy selected address");copy_->setObjectName("pgn-vanity-copy-selected");copy_->setToolTip("Copies the public address only. Keys are never copied to the clipboard.");
 verifyFile_=new QPushButton("Import &key file…");verifyFile_->setObjectName("pgn-vanity-verify-file");verifyFile_->setToolTip("Checks a Horizon Riecoin backup: address, descriptor checksum and Schnorr ownership. No wallet is changed.");
 remove_=new QPushButton("Remove selected…");remove_->setObjectName("pgn-vanity-remove-selected");remove_->setToolTip("Erases the selected keys from locked memory.");
 ownKeys->addWidget(export_);ownKeys->addWidget(copy_);ownKeys->addWidget(remove_);ownKeys->addStretch();auto* elsewhere=label("Keys from elsewhere:","quiet");elsewhere->setWordWrap(false);otherKeys->addStretch();otherKeys->addWidget(elsewhere);otherKeys->addWidget(verifyFile_);
 keyActions_->addLayout(ownKeys);keyActions_->addLayout(otherKeys);layout->addLayout(keyActions_);
 connect(export_,&QPushButton::clicked,this,[this]{exportSelected();});connect(copy_,&QPushButton::clicked,this,[this]{copySelected();});connect(verifyFile_,&QPushButton::clicked,this,[this]{verifyBackupFile();});connect(remove_,&QPushButton::clicked,this,[this]{removeSelected();});
 connect(results_,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){if(item->column()!=0)return;const auto id=item->data(Qt::UserRole).toString();if(item->checkState()==Qt::Checked)checked_.insert(id);else checked_.remove(id);updateKeyActions();});
 connect(results_->horizontalHeader(),&QHeaderView::sectionClicked,this,[this](int column){if(column!=0)return;bool all=true;for(int row=0;row<results_->rowCount();++row)all&=results_->item(row,0)->checkState()==Qt::Checked;for(int row=0;row<results_->rowCount();++row)results_->item(row,0)->setCheckState(all?Qt::Unchecked:Qt::Checked);});
 for(auto* input:{prefix_,suffix_})input->installEventFilter(this);
 connect(prefix_,&QLineEdit::textChanged,this,[this]{patternInputChanged();});connect(suffix_,&QLineEdit::textChanged,this,[this]{patternInputChanged();});connect(patternModes_,&QButtonGroup::idClicked,this,[this]{patternInputChanged();});
 connect(generate_,&QPushButton::clicked,this,[this]{begin();});
 connect(cancel_,&QPushButton::clicked,this,[this]{batch_.stop();cancelled_=true;state_->setText("Stopping the search safely · worker memory is erased…");m_search.cancel();cancel_->setEnabled(false);});
 timer_=new QTimer(this);timer_->setInterval(200);connect(timer_,&QTimer::timeout,this,[this]{poll();});
 qApp->installEventFilter(this);
 // GPUs: discovery loads the driver only and never launches a kernel; no GPU is selected automatically.
 try{discovery_=std::async(std::launch::async,[]{Discovery r;r.devices=availableCudaDevices(r.error);return r;});discovering_=true;timer_->start();}catch(...){discovering_=false;}
 patternInputChanged();loadResults();
 // QA only (off-screen captures): HORIZON_RIECOIN_VANITY_QA=<prefix> runs a real 3-address CPU search.
 if(const auto qa=qEnvironmentVariable("HORIZON_RIECOIN_VANITY_QA");!qa.isEmpty())QTimer::singleShot(300,this,[this,qa]{prefix_->setText(qa);devices_.front().box->setChecked(true);count_->setValue(3);begin();});
}

RiecoinVanityWorkspace::~RiecoinVanityWorkspace(){m_search.cancel();if(discovering_)discovery_.wait();}

bool RiecoinVanityWorkspace::eventFilter(QObject* watched,QEvent* event){
 if((watched==prefix_||watched==suffix_)&&(event->type()==QEvent::FocusIn||event->type()==QEvent::FocusOut)){
  patternField_->setProperty("focused",event->type()==QEvent::FocusIn);patternField_->style()->unpolish(patternField_);patternField_->style()->polish(patternField_);
 }
 // The tab is not a top-level window: guard its Horizon window against losing unexported keys.
 if(event->type()==QEvent::Close&&watched==window()){std::vector<Entry*> all;for(auto& e:entries_)all.push_back(e.get());if(!mayDiscard(all)){static_cast<QCloseEvent*>(event)->ignore();return true;}}
 return QWidget::eventFilter(watched,event);
}

void RiecoinVanityWorkspace::resizeEvent(QResizeEvent* event){QWidget::resizeEvent(event);if(composer_){const bool compact=width()<800;composer_->setDirection(compact?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);composer_->setStretch(0,compact?0:3);composer_->setStretch(1,compact?0:2);keyActions_->setDirection(width()<1000?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);}QTimer::singleShot(0,this,[this]{arrangeResults();});}

QString RiecoinVanityWorkspace::patternPrefix()const{return patternModes_->checkedId()==1?QString{}:prefix_->text();}
QString RiecoinVanityWorkspace::patternSuffix()const{return patternModes_->checkedId()==0?QString{}:suffix_->text();}
bool RiecoinVanityWorkspace::cudaSelected()const{for(const auto& d:devices_)if(d.gpu&&d.box->isChecked())return true;return false;}

void RiecoinVanityWorkspace::patternInputChanged(){
 prefix_->setVisible(patternModes_->checkedId()!=1);suffix_->setVisible(patternModes_->checkedId()!=0);
 for(auto* edit:{prefix_,suffix_}){const auto lower=lowercase(edit->text());if(lower!=edit->text()){QSignalBlocker block(edit);const int cursor=edit->cursorPosition();edit->setText(lower);edit->setCursorPosition(cursor);}}
 Pattern compiled;QString error;patternReady_=Pattern::compile(patternPrefix(),patternSuffix(),compiled,error);patternBits_=patternReady_?compiled.constrainedBits:0;
 updatePreview();
 if(!patternReady_){patternFeedback_->setStyleSheet(WalletHintStyle()+"color:#ffad4a;");patternFeedback_->setText(error);}else showPatternReady();
 updateKeyActions();
}
// The address as it will look: network prefix, the chosen characters, random ones as dots.
void RiecoinVanityWorkspace::updatePreview(){
 const int start=int(patternPrefix().size()),end=int(patternSuffix().size()),middle=std::max(0,AddressLength-int(FixedPrefix.size())-start-end);
 preview_->setText(QString("<span>Your address&nbsp;&nbsp;</span><span style=\"color:#9fc4c4\">%1</span><span style=\"color:#69efc5\">%2</span><span style=\"color:#3f6268\">%3</span><span style=\"color:#69efc5\">%4</span>")
  .arg(FixedPrefix,patternPrefix().toHtmlEscaped(),QString(middle,QChar(0x2022)),patternSuffix().toHtmlEscaped()));
}
// Odds of the pattern and the time to expect at the last measured speed.
void RiecoinVanityWorkspace::showPatternReady(){
 if(!patternReady_||!patternFeedback_)return;patternFeedback_->setStyleSheet(WalletHintStyle()+"color:#8fdcc0;");
 if(!patternBits_){patternFeedback_->setText("Ready · no pattern: any address matches, found at once.");return;}
 const double odds=std::pow(2.0,patternBits_);const bool several=countChoices_->checkedId()==0||count_->value()>1;
 const auto time=lastRate_<=0?QString(" · the time appears once a search has measured this PC's speed")
  :several?QString(" · about %1 per address at %2").arg(vanityDuration(odds/lastRate_),vanityRate(lastRate_))
  :QString(" · 50% chance within %1 at %2").arg(vanityDuration(vanityTriesFor(0.5,odds)/lastRate_),vanityRate(lastRate_));
 patternFeedback_->setText(QString("Ready · about 1 address in %1 matches").arg(vanityCount(odds))+time);
}
void RiecoinVanityWorkspace::showFound(){batchCount_->setText(QString::number(batch_.found())+(batch_.target()?QString(" / %1 found").arg(batch_.target()):QString(" found")));}
// Progress as a probability (1-(1-1/d)^n), never a fake bar; the next target moves on once passed.
void RiecoinVanityWorkspace::showProgress(quint64 tried,double rate,qint64 ms){
 const double chance=vanityChance(double(tried),searchDifficulty_);chance_->setValue(int(std::lround(chance*1000)));
 QString next;for(const double target:{0.5,0.9,0.99})if(chance<target){if(rate>0)next=QString(" · %1% within %2").arg(int(target*100)).arg(vanityDuration((vanityTriesFor(target,searchDifficulty_)-double(tried))/rate));break;}
 stats_->setText(QString("%1 · %2 tried · %3 elapsed").arg(vanityRate(rate),vanityCount(double(tried)),vanityDuration(ms/1000.))+next);stats_->show();
 if(!cancelled_)state_->setText(batch_.target()?QString("Searching for address %1 of %2…").arg(batch_.found()+1).arg(batch_.target()):QString("Searching for address %1 · continues until you stop…").arg(batch_.found()+1));
}
void RiecoinVanityWorkspace::busy(bool b){busy_=b;count_->setEnabled(!b&&countChoices_->checkedId()!=0);for(auto* button:countChoices_->buttons())button->setEnabled(!b);prefix_->setEnabled(!b);suffix_->setEnabled(!b);for(auto* mode:patternModes_->buttons())mode->setEnabled(!b);
 for(auto* type:keyTypes_->buttons())type->setEnabled(!b&&!(cudaSelected()&&keyTypes_->id(type)==int(KeyType::Tr)));cancel_->setEnabled(b);chance_->setVisible(b);if(b)chance_->setValue(0);else{stats_->hide();showPatternReady();}updateKeyActions();}
void RiecoinVanityWorkspace::arrangeResults(){if(!results_)return;const int available=std::max(0,results_->viewport()->width()-32);results_->setColumnWidth(0,32);results_->setColumnWidth(2,available*13/100);results_->setColumnWidth(3,available*10/100);results_->setColumnWidth(4,available*16/100);results_->setColumnWidth(5,available*18/100);empty_->setGeometry(results_->viewport()->rect().adjusted(24,0,-24,0));}
void RiecoinVanityWorkspace::updateKeyActions(){
 if(!export_||!results_)return;devicePicker_->setEnabled(!busy_);
 export_->setText(QString("Export selected (%1)…").arg(checked_.size()));export_->setEnabled(!busy_&&!checked_.isEmpty());copy_->setEnabled(checked_.size()==1);
 remove_->setEnabled(!busy_&&!checked_.isEmpty());verifyFile_->setEnabled(!busy_);generate_->setEnabled(!busy_&&patternReady_&&devicePicker_->selectedCount()>0&&!discovering_);
}
void RiecoinVanityWorkspace::loadResults(){
 const QSignalBlocker block(results_);results_->setRowCount(int(entries_.size()));
 QFont mono=results_->font();mono.setFamilies({"Cascadia Mono","Consolas","DejaVu Sans Mono"});mono.setStyleHint(QFont::Monospace);
 for(int row=0;row<int(entries_.size());++row){
  const auto& e=*entries_[std::size_t(row)];
  auto* check=new QTableWidgetItem;check->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsUserCheckable);check->setData(Qt::UserRole,e.id);check->setCheckState(checked_.contains(e.id)?Qt::Checked:Qt::Unchecked);results_->setItem(row,0,check);
  const QStringList values{e.key->address(),e.prefix.isEmpty()&&e.suffix.isEmpty()?(e.origin.isEmpty()?QString("Random"):e.origin):e.prefix+"…"+e.suffix,QString("Mainnet"),
   e.created.toLocalTime().toString("yyyy-MM-dd HH:mm"),e.exported?QString("Exported · in memory"):QString("In memory · not exported")};
  for(int column=0;column<values.size();++column){auto* cell=new QTableWidgetItem(values[column]);cell->setTextAlignment(Qt::AlignLeft|Qt::AlignVCenter);cell->setToolTip(values[column]);results_->setItem(row,column+1,cell);}
  auto* address=results_->item(row,1);address->setFont(mono);address->setToolTip(values[0]+"\n"+e.key->publicDescriptor());
  address->setData(VanityAddressDelegate::FixedLength,int(FixedPrefix.size()));address->setData(VanityAddressDelegate::StartLength,int(e.prefix.size()));address->setData(VanityAddressDelegate::EndLength,int(e.suffix.size()));
  if(!e.exported)results_->item(row,5)->setForeground(QColor("#ffad4a"));
 }
 const auto kept=entries_.size();saved_->setText(kept==1?QString("1 in memory on this PC"):QString("%1 in memory on this PC").arg(kept));empty_->setVisible(entries_.empty());
 arrangeResults();updateKeyActions();
}

void RiecoinVanityWorkspace::begin(){
 if(busy_||!patternReady_)return;
 const bool cuda=cudaSelected();
 if(cuda&&QMessageBox::warning(this,"Start GPU vanity search","Use only GPUs allocated to this search. Vanity work can compete with mining; no miner is stopped or paused automatically. Continue on the checked GPUs?",QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
 searchDifficulty_=std::pow(2.0,patternBits_);cancelled_=false;
 if(!batch_.start(countChoices_->checkedId()==0?0:count_->value()))return;
 showFound();busy(true);
 if(!startItem()){batch_.fail(item_);endBatch();return;}
 timer_->start();
}
bool RiecoinVanityWorkspace::startItem(){
 item_=batch_.beginItem();if(!item_)return false;QString error;bool started=false;
 if(cudaSelected()){QStringList uuids;for(const auto& d:devices_)if(d.gpu&&d.box->isChecked())uuids<<d.id;started=m_search.startCuda(patternPrefix(),patternSuffix(),uuids,error);
  if(started)state_->setText("GPU startup · public-vector checks must pass on every selected GPU before searching…");}
 else{started=m_search.start(patternPrefix(),patternSuffix(),KeyType(keyTypes_->checkedId()),unsigned(cpuThreads()),error);if(started)state_->setText("Searching this PC's CPU · no network or GPU activity…");}
 if(!started)state_->setText(error.isEmpty()?QString("The search could not start."):error);
 return started;
}
void RiecoinVanityWorkspace::poll(){
 if(discovering_&&discovery_.wait_for(std::chrono::seconds(0))==std::future_status::ready){
  auto found=discovery_.get();discovering_=false;
  for(const auto& gpu:found.devices){auto name=gpu.name;name.remove("NVIDIA GeForce ");
   auto* box=devicePicker_->addDevice(gpu.uuid,QString("%1 · GPU").arg(name),VanityDevicePicker::Kind::Gpu,true,false);box->setToolTip(QString("%1 · %2 · CUDA %3.%4").arg(gpu.name,gpu.uuid).arg(gpu.major).arg(gpu.minor));
   devices_.push_back({gpu.uuid,true,box});}
  if(!busy_)timer_->stop();updateKeyActions();
 }
 if(!busy_)return;
 const auto s=m_search.snapshot();
 if(s.running){if(s.addressesPerSecond>0)lastRate_=s.addressesPerSecond;showProgress(s.tested,s.addressesPerSecond,qint64(s.elapsedSeconds*1000));return;}
 if(!s.error.isEmpty()){state_->setText(s.error);batch_.fail(item_);endBatch();return;}
 if(auto key=m_search.takeResult()){
  addEntry(std::move(key),{});
  switch(batch_.accept(item_)){
   case VanityBatch::Completion::Next:showFound();if(!startItem()){batch_.fail(item_);endBatch();}return;
   case VanityBatch::Completion::Finish:showFound();endBatch();return;
   case VanityBatch::Completion::Ignored:break;
  }
 }
 batch_.fail(item_);endBatch();
}
void RiecoinVanityWorkspace::endBatch(){
 batch_.finish();timer_->stop();if(discovering_)timer_->start();showFound();
 const auto found=batch_.found();
 state_->setText(found?QString("%1 found · ownership verified · export and verify each backup before you use an address.").arg(found)
  :cancelled_?QString("Search stopped · no address found; worker memory erased."):state_->text());
 busy(false);
}
void RiecoinVanityWorkspace::addEntry(std::unique_ptr<KeyMaterial> key,const QString& origin){
 auto entry=std::make_unique<Entry>();entry->id=QUuid::createUuid().toString(QUuid::WithoutBraces);entry->created=QDateTime::currentDateTimeUtc();entry->origin=origin;
 if(origin.isEmpty()){entry->prefix=patternPrefix();entry->suffix=patternSuffix();}else entry->exported=true;
 entry->key=std::move(key);entries_.insert(entries_.begin(),std::move(entry));loadResults();
}
std::vector<RiecoinVanityWorkspace::Entry*> RiecoinVanityWorkspace::selectedEntries(){std::vector<Entry*> out;for(auto& e:entries_)if(checked_.contains(e->id))out.push_back(e.get());return out;}
bool RiecoinVanityWorkspace::mayDiscard(const std::vector<Entry*>& entries){
 int unexported=0;for(const auto* e:entries)unexported+=!e->exported;
 return !unexported||QMessageBox::warning(this,"Unexported private keys",QString("%1 of these keys %2 not been exported. Discarding them can permanently lose access to funds sent to their addresses. Discard?").arg(unexported).arg(unexported==1?"has":"have"),QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Discard;
}
void RiecoinVanityWorkspace::exportSelected(){
 const auto chosen=selectedEntries();if(chosen.empty()||busy_)return;
 if(QMessageBox::warning(this,"Export unencrypted private keys","Anyone who obtains these PLAINTEXT backups can spend the funds of their addresses. Choose a private offline location, not a cloud-synced or shared folder. Continue?",QMessageBox::Save|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Save)return;
 const auto folder=QFileDialog::getExistingDirectory(this,"Folder for the private Riecoin backups (files are never overwritten)");if(folder.isEmpty())return;
 int written=0;QString error;
 for(auto* e:chosen){const auto path=QDir(folder).filePath(QString("riecoin-vanity-%1.txt").arg(e->key->address()));if(QFileInfo::exists(path)){error=QString("%1 already exists; it was not overwritten.").arg(QFileInfo(path).fileName());continue;}
  QString failure;if(e->key->exportBackup(path,failure)){e->exported=true;++written;}else error=failure;}
 loadResults();state_->setText(QString("Exported %1 of %2 · owner-only plaintext backups · verify them before depositing funds.").arg(written).arg(chosen.size())+(error.isEmpty()?QString{}:QString(" ")+error));
}
void RiecoinVanityWorkspace::copySelected(){const auto chosen=selectedEntries();if(chosen.size()!=1)return;QApplication::clipboard()->setText(chosen.front()->key->address());state_->setText("Address copied · public address only, never the key.");}
void RiecoinVanityWorkspace::verifyBackupFile(){
 if(busy_)return;const auto path=QFileDialog::getOpenFileName(this,"Verify an existing Riecoin vanity backup",QString(),"Private key backup (*.txt);;All files (*)");if(path.isEmpty())return;
 QString error;auto key=KeyMaterial::restoreBackup(path,error);if(!key){state_->setText(error);return;}
 const auto address=key->address();addEntry(std::move(key),QString("Backup file"));state_->setText(QString("Verified %1 · address, descriptor checksum and Schnorr ownership · no wallet changed.").arg(address));
}
void RiecoinVanityWorkspace::removeSelected(){
 auto chosen=selectedEntries();if(chosen.empty()||busy_||!mayDiscard(chosen))return;
 entries_.erase(std::remove_if(entries_.begin(),entries_.end(),[this](const auto& e){return checked_.contains(e->id);}),entries_.end());
 checked_.clear();loadResults();state_->setText(QString("%1 removed · locked key memory erased.").arg(chosen.size()));
}
