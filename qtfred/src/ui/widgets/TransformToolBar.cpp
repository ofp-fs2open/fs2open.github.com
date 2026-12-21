#include "TransformToolBar.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QSettings>
#include <QSignalBlocker>
#include <QToolBar>
#include <QToolButton>

#include <globalincs/linklist.h>
#include <iff_defs/iff_defs.h>
#include <math/vecmat.h>
#include <mission/missionparse.h>
#include <missioneditor/common.h>
#include <object/object.h>
#include <ship/ship.h>

#include "mission/Editor.h"
#include "mission/EditorViewport.h"
#include "mission/object.h"
#include "ui/Theme.h"

#include <cmath>
#include <functional>

namespace fso::fred {

namespace {

// Number of decimals in the boxes
constexpr int BOX_DECIMALS = 2;

constexpr double POSITION_LIMIT = 99999.99;
constexpr double ANGLE_LIMIT = 360.0;

const char* const SETTING_PIVOT_MOVE = "FredView/transformPivotMove";
const char* const SETTING_PIVOT_ROTATE = "FredView/transformPivotRotate";
// Older settings stored a Local on/off bool per mode; on was Individual, off Group
const char* const SETTING_LOCAL_MOVE = "FredView/transformLocalMove";
const char* const SETTING_LOCAL_ROTATE = "FredView/transformLocalRotate";

bool isShipType(int type)
{
	return type == OBJ_SHIP || type == OBJ_START;
}

// The value that a box shows for an object: the position, or the heading, pitch, and bank in degrees
double objectValue(int objnum, int axis, bool rotateMode)
{
	if (rotateMode) {
		angles ang{};
		vm_extract_angles_matrix(&ang, &Objects[objnum].orient);
		const float angle = (axis == 0) ? ang.h : (axis == 1) ? ang.p : ang.b;
		return fl_degrees(angle);
	}
	return Objects[objnum].pos.a1d[axis];
}

// Selects the item with the given data value, without a signal
void selectByData(QComboBox* combo, int value)
{
	QSignalBlocker blocker(combo);
	const int index = combo->findData(value);
	if (index >= 0) {
		combo->setCurrentIndex(index);
	}
}

// A spin box that reports each step that changes its value: the mouse wheel, the arrow buttons, and the Up, Down,
// Page Up, and Page Down keys. A step does not interpret typed text, so the toolbar can apply it at once.
class StepSpinBox : public QDoubleSpinBox {
  public:
	using QDoubleSpinBox::QDoubleSpinBox;

	// Gets the value before the step
	std::function<void(double)> onStep;

	void stepBy(int steps) override
	{
		const double before = value();
		QDoubleSpinBox::stepBy(steps);
		if (value() != before && onStep) {
			onStep(before);
		}
	}
};

} // namespace

TransformToolBar::TransformToolBar(QToolBar* toolbar, Editor* editor, EditorViewport* viewport, QWidget* viewportWidget)
	: QObject(toolbar), _toolbar(toolbar), _editor(editor), _viewport(viewport), _viewportWidget(viewportWidget)
{
	QSettings settings;
	auto loadPivot = [&settings](const char* key, const char* oldLocalKey) {
		const int fallback =
			static_cast<int>(settings.value(oldLocalKey, false).toBool() ? PivotMode::Individual : PivotMode::Group);
		const int v = settings.value(key, fallback).toInt();
		return (v >= 0 && v <= static_cast<int>(PivotMode::Align)) ? static_cast<PivotMode>(v) : PivotMode::Group;
	};
	_pivotMove = loadPivot(SETTING_PIVOT_MOVE, SETTING_LOCAL_MOVE);
	_pivotRotate = loadPivot(SETTING_PIVOT_ROTATE, SETTING_LOCAL_ROTATE);

	addWidgets();
}

void TransformToolBar::saveSettings() const
{
	QSettings settings;
	settings.setValue(SETTING_PIVOT_MOVE, static_cast<int>(_pivotMove));
	settings.setValue(SETTING_PIVOT_ROTATE, static_cast<int>(_pivotRotate));
}

void TransformToolBar::markLayersChanged()
{
	_layersChanged = true;
}

bool TransformToolBar::isTransformBox(const QObject* object) const
{
	return boxAxis(object) >= 0;
}

bool TransformToolBar::keepsFocus(const QObject* object) const
{
	return isTransformBox(object) || (object != nullptr && object == _tabFocused);
}

int TransformToolBar::boxAxis(const QObject* object) const
{
	if (object == nullptr) {
		return -1;
	}
	for (int axis = 0; axis < 3; ++axis) {
		if (object == _boxes[axis]) {
			return axis;
		}
	}
	return -1;
}

void TransformToolBar::addFixedSpacer(int width)
{
	auto* spacer = new QWidget(_toolbar);
	spacer->setFixedWidth(width);
	_toolbar->addWidget(spacer);
}

void TransformToolBar::addWidgets()
{
	_toolbar->setContextMenuPolicy(Qt::PreventContextMenu);
	_toolbar->setVisible(true);

	auto addLabel = [this](const QString& text) {
		auto* label = new QLabel(text, _toolbar);
		label->setContentsMargins(0, 0, 4, 0);
		_toolbar->addWidget(label);
		return label;
	};

	// ---- Left section: camera move and rotation speed selectors ---------------
	addFixedSpacer(8);

	addLabel(tr("Camera Move:"));
	_moveSpeedCombo = new QComboBox(_toolbar);
	_moveSpeedCombo->setFixedWidth(72);
	_moveSpeedCombo->setToolTip(tr("Camera movement speed (mirrors the Speed > Movement menu)"));
	for (int v : {1, 2, 3, 5, 8, 10, 50, 100})
		_moveSpeedCombo->addItem(tr("x%1").arg(v), v);
	_toolbar->addWidget(_moveSpeedCombo);
	connect(_moveSpeedCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		_viewport->camera.setPhysicsSpeed(_moveSpeedCombo->itemData(idx).toInt());
	});

	addFixedSpacer(8);

	addLabel(tr("Camera Rot:"));
	_rotSpeedCombo = new QComboBox(_toolbar);
	_rotSpeedCombo->setFixedWidth(72);
	_rotSpeedCombo->setToolTip(tr("Camera rotation speed (mirrors the Speed > Rotation menu)"));
	// Labels match the existing menu (physics_rot / ~2 ≈ displayed multiplier)
	for (auto [label, val] : std::initializer_list<std::pair<const char*, int>>{
			 {"x1", 2}, {"x5", 10}, {"x12", 25}, {"x25", 50}, {"x50", 100}})
		_rotSpeedCombo->addItem(tr(label), val);
	_toolbar->addWidget(_rotSpeedCombo);
	connect(_rotSpeedCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		_viewport->camera.setPhysicsRot(_rotSpeedCombo->itemData(idx).toInt());
	});

	addFixedSpacer(8);

	// ---- Single expanding spacer pushes everything to the right side -------
	auto* leftSpacer = new QWidget(_toolbar);
	leftSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	_transformSectionAnchor = _toolbar->addWidget(leftSpacer);

	// ---- IFF / Team selector -----------------------------------------------
	// The IFF items are added in update(), after the tables fill Iff_info.
	addLabel(tr("IFF:"));
	_iffCombo = new QComboBox(_toolbar);
	_iffCombo->setFixedWidth(130);
	_iffCombo->setToolTip(tr("IFF of the selected ship(s). Changes apply to all marked ships."));
	_toolbar->addWidget(_iffCombo);
	connect(_iffCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		if (idx < 0) return;
		if (_iffHandler) {
			_iffHandler(idx);
			return;
		}
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (p->flags[Object::Object_Flags::Marked] && isShipType(p->type))
				Ships[p->instance].team = idx;
		}
		_editor->missionChanged();
	});

	// QToolBar aligns the tops of its widgets, and the widget types have different heights. Give the Local button
	// and the boxes the height of the combo boxes, so that the bottom edges also align.
	const int rowHeight = _iffCombo->sizeHint().height();

	addFixedSpacer(8);

	// ---- Local-axes toggle ----
	// ---- Pivot mode: how the other marked objects follow the current one ----
	_pivotButton = new QToolButton(_toolbar);
	_pivotButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	_pivotButton->setPopupMode(QToolButton::InstantPopup);
	_pivotButton->setFixedSize(28, rowHeight);
	_pivotButton->setToolTip(tr("Pivot: how the other marked objects follow the current one (X cycles)\n"
								"Group: they keep formation, orbiting the current object\n"
								"Individual: each moves and turns in place by the same amount\n"
								"Align: each turns to the current object's facing, and typed values set them all to the same value"));
	auto* pivotMenu = new QMenu(_pivotButton);
	auto* pivotGroup = new QActionGroup(pivotMenu);
	struct PivotInfo {
		const char* text;
		const char* icon;
	};
	// in PivotMode order
	static const PivotInfo pivotInfo[] = {
		{QT_TR_NOOP("Group"), "pivotgroup"},
		{QT_TR_NOOP("Individual"), "pivotlocal"},
		{QT_TR_NOOP("Align"), "pivotalign"},
	};
	for (int i = 0; i < 3; ++i) {
		auto* act = pivotMenu->addAction(tr(pivotInfo[i].text));
		act->setCheckable(true);
		pivotGroup->addAction(act);
		bindThemeIcon(act, QString::fromLatin1(pivotInfo[i].icon));
		// The button shows the checked mode's icon; changed also fires when a theme swaps the icon
		connect(act, &QAction::changed, this, [this, act]() {
			if (act->isChecked())
				_pivotButton->setIcon(act->icon());
		});
		connect(act, &QAction::triggered, this, [this, i]() { setPivotMode(static_cast<PivotMode>(i)); });
		_pivotActions[i] = act;
	}
	_pivotButton->setMenu(pivotMenu);
	_toolbar->addWidget(_pivotButton);

	addFixedSpacer(8);

	// ---- Spin boxes (position or orientation) ------------------------------
	_modeLabel = addLabel(tr("Pos"));
	_modeLabel->setMinimumWidth(24);

	for (auto& box : _boxes) {
		const int axis = static_cast<int>(&box - _boxes.data());
		auto*& label = _axisLabels[axis];
		label = new QLabel(_toolbar);
		label->setContentsMargins(4, 0, 2, 0);
		_toolbar->addWidget(label);

		auto* stepBox = new StepSpinBox(_toolbar);
		stepBox->onStep = [this, axis](double before) { applyStep(axis, before); };
		box = stepBox;
		box->setDecimals(BOX_DECIMALS);
		box->setRange(-POSITION_LIMIT, POSITION_LIMIT);
		box->setFixedWidth(90);
		box->setFixedHeight(rowHeight);
		box->setKeyboardTracking(false);
		_toolbar->addWidget(box);
	}
	_axisLabels[0]->setText(tr("X"));
	_axisLabels[1]->setText(tr("Y"));
	_axisLabels[2]->setText(tr("Z"));

	// ---- Object radius (read-only) -----------------------------------------
	addFixedSpacer(8);

	addLabel(tr("Radius:"));
	_radiusLabel = new QLabel(tr("--"), _toolbar);
	_radiusLabel->setFixedWidth(64);
	_radiusLabel->setToolTip(tr("Bounding radius of the selected object"));
	_toolbar->addWidget(_radiusLabel);

	addFixedSpacer(8);

	// ---- Layer selector ----------------------------------------------------
	addLabel(tr("Layer:"));
	_layerCombo = new QComboBox(_toolbar);
	_layerCombo->setFixedWidth(130);
	_layerCombo->setToolTip(tr("Layer of the selected object(s). Choosing a layer moves all marked objects to it."));
	_toolbar->addWidget(_layerCombo);
	connect(_layerCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		if (idx < 0) return;
		SCP_string layerName = _layerCombo->itemText(idx).toUtf8().constData();
		if (_layerHandler) {
			_layerHandler(layerName);
			return;
		}
		_viewport->moveMarkedObjectsToLayer(layerName, nullptr);
		_editor->missionChanged();
	});

	addFixedSpacer(12);

	for (auto* control : _toolbar->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
		control->installEventFilter(this);
	}
}

void TransformToolBar::update()
{
	const int  curObj     = _editor->currentObject;
	const int  numMarked  = _editor->getNumMarked();
	const bool valid      = query_valid_object(curObj);
	const bool rotateMode = _viewport->Editing_mode == CursorMode::Rotating;
	const bool selectMode = _viewport->Editing_mode == CursorMode::Selecting;
	const bool isShip     = valid && isShipType(Objects[curObj].type);
	const bool editable   = valid && !selectMode;

	updateBoxes(valid, rotateMode, editable);
	updatePivotButton(editable);
	updateCameraSpeeds();
	updateIff(valid, isShip, numMarked);
	updateRadius(valid, numMarked);
	updateLayer(valid, numMarked);
}

void TransformToolBar::updateBoxes(bool valid, bool rotateMode, bool editable)
{
	// A change of the current object or of the mode makes the typed value incorrect. Give the focus back to the
	// viewport before the code below changes the ranges, so that the box shows the new value.
	if (isTransformBox(QApplication::focusWidget()) && !editIsCurrent()) {
		_viewportWidget->setFocus(Qt::OtherFocusReason);
	}

	_modeLabel->setText(rotateMode ? tr("Ori") : tr("Pos"));
	const QString axisNames[3] = {rotateMode ? tr("H") : tr("X"), rotateMode ? tr("P") : tr("Y"),
		rotateMode ? tr("B") : tr("Z")};
	const double limit = rotateMode ? ANGLE_LIMIT : POSITION_LIMIT;

	// Change the range only when the mode changes. A setRange() call on each update stops the auto-repeat of a
	// held arrow button after one step.
	const bool rangeChanged = limit != _boxLimit;
	_boxLimit = limit;

	// A locked current object, or one docked to a locked ship, cannot be moved or turned
	const bool boxesEditable = editable && !(valid && Editor::isTransformHeld(_editor->currentObject));

	// An environment entity is not an object: it has a position but no orientation, so its boxes
	// are editable in Move mode only, and an asteroid handle only along the axes that handle can
	// move (a face handle is single-axis, a corner moves on all three).
	const EnvironmentObject env = _editor->currentEnvironment;
	const bool envMove = _viewport->Editing_mode == CursorMode::Moving;
	vec3d envPos = vmd_zero_vector;
	int envAxes = 0;
	bool envSelected = false;
	if (env == EnvironmentObject::VolumetricNebula && The_mission.volumetrics.has_value()) {
		envPos = The_mission.volumetrics->getPos();
		envAxes = 0x7;
		envSelected = true;
	} else if (env == EnvironmentObject::AsteroidField && _viewport->asteroidSpinboxTarget(&envPos, &envAxes)) {
		envSelected = true;
	}

	for (int axis = 0; axis < 3; ++axis) {
		auto* box = _boxes[axis];
		_axisLabels[axis]->setText(axisNames[axis]);
		if (rangeChanged) {
			box->setRange(-limit, limit);
		}

		if (envSelected) {
			box->setEnabled(envMove && (envAxes & (1 << axis)) != 0);
			// Do not change the value while the user types in the box
			if (!box->hasFocus()) {
				box->setValue(rotateMode ? 0.0 : static_cast<double>(envPos.a1d[axis]));
			}
		} else {
			box->setEnabled(boxesEditable);
			// Do not change the value while the user types in the box
			if (valid && !box->hasFocus()) {
				box->setValue(objectValue(_editor->currentObject, axis, rotateMode));
			}
		}
	}
}

void TransformToolBar::updatePivotButton(bool editable)
{
	// When the cursor mode changes, restore the last pivot setting for that mode
	const int mode = static_cast<int>(_viewport->Editing_mode);
	if (mode != _cachedMode) {
		_cachedMode = mode;
		if (_viewport->Editing_mode == CursorMode::Moving)
			_viewport->Pivot_mode = _pivotMove;
		else if (_viewport->Editing_mode == CursorMode::Rotating)
			_viewport->Pivot_mode = _pivotRotate;
		// Select mode: leave the pivot mode unchanged
	}

	const int current = static_cast<int>(_viewport->Pivot_mode);
	if (current >= 0 && current < static_cast<int>(_pivotActions.size()) && _pivotActions[current] != nullptr) {
		// setChecked() drives the button icon through the action's changed() signal
		_pivotActions[current]->setChecked(true);
	}
	_pivotButton->setEnabled(editable);
}

void TransformToolBar::setPivotMode(PivotMode mode)
{
	_viewport->Pivot_mode = mode;
	if (_viewport->Editing_mode == CursorMode::Moving)
		_pivotMove = mode;
	else if (_viewport->Editing_mode == CursorMode::Rotating)
		_pivotRotate = mode;

	const int index = static_cast<int>(mode);
	if (index >= 0 && index < static_cast<int>(_pivotActions.size()) && _pivotActions[index] != nullptr)
		_pivotActions[index]->setChecked(true);
}

void TransformToolBar::cyclePivotMode()
{
	// FRED2 bound "Rotate Locally" to X; here it steps through the three modes
	if (_pivotButton == nullptr || !_pivotButton->isEnabled())
		return;
	setPivotMode(static_cast<PivotMode>((static_cast<int>(_viewport->Pivot_mode) + 1) % 3));
}

void TransformToolBar::updateCameraSpeeds()
{
	// Keyboard shortcuts and the Speed menu also change the speeds
	selectByData(_moveSpeedCombo, _viewport->camera.getPhysicsSpeed());
	selectByData(_rotSpeedCombo, _viewport->camera.getPhysicsRot());
}

void TransformToolBar::updateIff(bool valid, bool isShip, int numMarked)
{
	if (!_iffPopulated && !Iff_info.empty()) {
		_iffPopulated = true;
		QSignalBlocker blocker(_iffCombo);
		for (const auto& iff : Iff_info)
			_iffCombo->addItem(QString::fromUtf8(iff.iff_name));
	}

	// Find the common IFF of the marked ships. -1 means mixed or no ship.
	int iffIndex = -1;
	bool anyShip = isShip;
	if (numMarked > 1) {
		anyShip = false;
		int firstIff = -2;
		bool allSame = true;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (!p->flags[Object::Object_Flags::Marked] || !isShipType(p->type)) continue;
			anyShip = true;
			const int team = Ships[p->instance].team;
			if (firstIff == -2) { firstIff = team; }
			else if (team != firstIff) { allSame = false; }
		}
		if (anyShip && allSame && firstIff >= 0) iffIndex = firstIff;
	} else if (valid && isShip) {
		iffIndex = Ships[Objects[_editor->currentObject].instance].team;
	}

	_iffCombo->setEnabled(anyShip);
	QSignalBlocker blocker(_iffCombo);
	_iffCombo->setCurrentIndex(iffIndex);  // -1 = blank for mixed
}

void TransformToolBar::updateRadius(bool valid, int numMarked)
{
	// The radius of the object for one object, and the bounding radius of the selection for more
	float radius = 0.0f;
	bool known = false;
	if (valid && numMarked <= 1) {
		radius = Objects[_editor->currentObject].radius;
		known = true;
	} else if (numMarked > 1 && obj_used_list.next != nullptr) {
		vec3d center;
		known = get_object_bounds(true, &center, &radius);
	}
	_radiusLabel->setText(known ? QString::number(static_cast<double>(radius), 'f', 1) : tr("--"));
}

void TransformToolBar::updateLayer(bool valid, int numMarked)
{
	if (_layersChanged) {
		QSignalBlocker blocker(_layerCombo);
		_layerCombo->clear();
		for (const auto& name : _viewport->getLayerNames())
			_layerCombo->addItem(QString::fromUtf8(name.c_str()));
		_layersChanged = false;
	}

	auto layerIndexOf = [this](int objnum) {
		return _layerCombo->findText(QString::fromUtf8(_viewport->getObjectLayerName(objnum).c_str()));
	};

	const bool anySelected = valid || numMarked > 0;
	_layerCombo->setEnabled(anySelected);

	// Find the common layer. -1 = blank for mixed layers.
	int layerIdx = -1;
	if (numMarked <= 1 && valid) {
		layerIdx = layerIndexOf(_editor->currentObject);
	} else if (numMarked > 1) {
		int firstLayer = -2;
		bool allSame = true;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (!p->flags[Object::Object_Flags::Marked]) continue;
			const int idx = layerIndexOf(OBJ_INDEX(p));
			if (firstLayer == -2) { firstLayer = idx; }
			else if (idx != firstLayer) { allSame = false; break; }
		}
		if (allSame && firstLayer >= 0) layerIdx = firstLayer;
	}

	QSignalBlocker blocker(_layerCombo);
	_layerCombo->setCurrentIndex(layerIdx);
}

bool TransformToolBar::eventFilter(QObject* watched, QEvent* event)
{
	// A control reached with Tab or Shift+Tab keeps the focus, so the toolbar can be walked with the keyboard. A
	// control focused with the mouse gives it back to the viewport, or a camera key would change its value. A popup
	// (a combo box list) leaves the record alone.
	if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) {
		const auto reason = static_cast<QFocusEvent*>(event)->reason();
		if (reason != Qt::PopupFocusReason) {
			const bool byKeyboard = reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason;
			if (event->type() == QEvent::FocusIn) {
				_tabFocused = byKeyboard ? watched : nullptr;
			} else if (watched == _tabFocused) {
				_tabFocused = nullptr;
			}
		}
	}

	const int axis = boxAxis(watched);
	if (axis < 0) {
		return QObject::eventFilter(watched, event);
	}
	auto* box = _boxes[axis];

	switch (event->type()) {
	case QEvent::FocusIn: {
		// The focus also comes back after a popup. The edit then continues, so keep the record. After a window
		// change, for example a modal dialog that moved the object, the update showed the new value in the box.
		// Thus start a new record, so that a typed value is compared with the value that the box shows.
		const auto reason = static_cast<QFocusEvent*>(event)->reason();
		if (reason != Qt::PopupFocusReason) {
			_edit = {_editor->currentObject, _viewport->Editing_mode, box->value()};
		}
		break;
	}
	case QEvent::ShortcutOverride: {
		// Do not let a menu shortcut or a control binding take Enter or Escape from the box
		const int key = static_cast<QKeyEvent*>(event)->key();
		if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape) {
			event->accept();
			return true;
		}
		break;
	}
	case QEvent::KeyPress: {
		// Enter applies the value. Escape discards it. Both give the focus back to the viewport, so that the
		// keyboard controls work again. Tab and Shift+Tab apply a changed value and move on. All other focus changes
		// discard the value.
		const auto* keyEvent = static_cast<QKeyEvent*>(event);
		const int key = keyEvent->key();
		const bool tab = (key == Qt::Key_Tab && keyEvent->modifiers() == Qt::NoModifier) ||
			(key == Qt::Key_Backtab && keyEvent->modifiers() == Qt::ShiftModifier);
		if (tab) {
			// unlike Enter, an unchanged value must not align the other marked objects on the way through
			box->interpretText();
			if (valueChanged(box->value())) {
				applyValue(axis, box->value());
			}
			break;
		}
		if (key == Qt::Key_Return || key == Qt::Key_Enter) {
			box->interpretText();
			applyValue(axis, box->value());
		} else if (key != Qt::Key_Escape) {
			break;
		}
		_viewportWidget->setFocus(Qt::OtherFocusReason);
		return true;
	}
	default:
		break;
	}
	return QObject::eventFilter(watched, event);
}

bool TransformToolBar::valueChanged(double value) const
{
	const double scale = std::pow(10.0, BOX_DECIMALS);
	return std::abs(value - _edit.startValue) >= 0.5 / scale;
}

bool TransformToolBar::editIsCurrent() const
{
	return _editor->currentObject == _edit.object && _viewport->Editing_mode == _edit.mode;
}

void TransformToolBar::applyStep(int axis, double before)
{
	// The box shows the value of the current object: the update gives a box with the focus back to the viewport
	// when the object or the mode changes. Thus the step is for the current object, also if the box did not have
	// the focus before the step. The value before the step is the start value, so that a step with Local on
	// moves each object by exactly one step.
	auto* box = _boxes[axis];
	_edit = {_editor->currentObject, _viewport->Editing_mode, before};

	const int curObj = _editor->currentObject;
	if (query_valid_object(curObj) && Objects[curObj].flags[Object::Object_Flags::Locked_from_editing]) {
		// applyValue() refuses a locked object. Show the value of the object again.
		QSignalBlocker blocker(box);
		box->setValue(objectValue(curObj, axis, _viewport->Editing_mode == CursorMode::Rotating));
		_edit.startValue = box->value();
		return;
	}

	applyValue(axis, box->value());

	// A later Enter must not apply the same value again
	_edit.startValue = box->value();
}

void TransformToolBar::setApplyHandler(std::function<void(int axis, double value)> handler)
{
	_applyHandler = std::move(handler);
}

void TransformToolBar::setIffHandler(std::function<void(int iff)> handler)
{
	_iffHandler = std::move(handler);
}

void TransformToolBar::setLayerHandler(std::function<void(const SCP_string& layerName)> handler)
{
	_layerHandler = std::move(handler);
}

void TransformToolBar::applyValue(int axis, double value)
{
	// Only apply an edit that still belongs to the current object and mode
	if (!editIsCurrent())
		return;

	// Align is the one mode that means to write the same value to every marked object, so there an
	// unchanged value is the point. Anywhere else an untouched box must not write back what it
	// shows: the boxes are rounded to BOX_DECIMALS, and Enter would move everything by that much.
	const bool alignAll = _editor->getNumMarked() > 1 && _viewport->Pivot_mode == PivotMode::Align;
	if (!valueChanged(value) && !alignAll)
		return;

	// The main window does the write. Its handler covers what this widget does not know about: the
	// undo step, objects held by a transform lock, the Group/Individual/Align pivot modes, and the
	// environment entities, which are not objects at all.
	if (_applyHandler)
		_applyHandler(axis, value);
}

} // namespace fso::fred
