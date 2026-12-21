#pragma once

#include <QObject>

#include <mission/FredRenderer.h>

#include <array>
#include <functional>

class QAction;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QToolBar;
class QToolButton;
class QWidget;

namespace fso::fred {

class Editor;
class EditorViewport;

/**
 * The bottom toolbar of the main window: the camera speeds, the IFF and the Local mode of the marked objects, the
 * X/Y/Z (or H/P/B) boxes of the current object, its radius, and its layer.
 *
 * A box keeps the focus while the user types. Enter applies the typed value to the edited axis only, and Tab or
 * Shift+Tab applies it and moves to the next or previous control. Escape and all other focus changes discard it. A
 * step with the mouse wheel, the arrow buttons, or the Up and Down keys applies at once. The other controls keep the
 * focus only when the user reached them with Tab or Shift+Tab.
 */
class TransformToolBar : public QObject {
	Q_OBJECT

  public:
	// Adds the widgets to toolbar. viewportWidget gets the focus back after an edit in a box.
	TransformToolBar(QToolBar* toolbar, Editor* editor, EditorViewport* viewport, QWidget* viewportWidget);

	// Updates the widgets from the editor state. Call this function on each idle tick.
	void update();

	// The layer list changed. The layer combo box rebuilds its list at the next update.
	void markLayersChanged();

	// Returns true if the object must keep the focus: a box, or a control that the user reached with Tab
	bool keepsFocus(const QObject* object) const;

	// Writes the pivot preference of each mode to the settings
	void saveSettings() const;

	// Steps the pivot mode to the next one, for the X shortcut that the main window owns. Does
	// nothing while the pivot button is disabled.
	void cyclePivotMode();

	// Sets the handler that writes a typed or stepped box value to the mission. The main window
	// supplies it: in OFP that write goes through the undo system, the transform locks, the three
	// pivot modes and the environment entities, none of which this widget knows about.
	void setApplyHandler(std::function<void(int axis, double value)> handler);

	// The IFF and Layer combos mutate the mission too, so they go through the main window for the
	// same reason. Without a handler each writes directly and cannot be undone.
	void setIffHandler(std::function<void(int iff)> handler);
	void setLayerHandler(std::function<void(const SCP_string& layerName)> handler);

	// The action the transform section starts at. The main window inserts its own camera widgets
	// before this one, so they sit between the speed combos and the transform controls.
	QAction* transformSectionAnchor() const { return _transformSectionAnchor; }

  protected:
	bool eventFilter(QObject* watched, QEvent* event) override;

  private:
	// The state when a box got the focus. Enter applies the typed value only if the current object and the mode
	// did not change, and only if the value is different from the start value.
	struct Edit {
		int object = -1;
		CursorMode mode = CursorMode::Selecting;
		double startValue = 0.0;
	};

	void addWidgets();
	void addFixedSpacer(int width);
	void updateBoxes(bool valid, bool rotateMode, bool editable);
	void updatePivotButton(bool editable);
	void setPivotMode(PivotMode mode);
	void updateCameraSpeeds();
	void updateIff(bool valid, bool isShip, int numMarked);
	void updateRadius(bool valid, int numMarked);
	void updateLayer(bool valid, int numMarked);

	bool isTransformBox(const QObject* object) const;
	// Returns 0, 1, or 2 for a box, and -1 for all other objects
	int boxAxis(const QObject* object) const;
	bool editIsCurrent() const;
	// Returns true if value differs from the start value by more than the boxes show
	bool valueChanged(double value) const;
	// A step changed the value of a box from "before". Apply it at once.
	void applyStep(int axis, double before);
	void applyValue(int axis, double value);

	QToolBar* _toolbar;
	Editor* _editor;
	EditorViewport* _viewport;
	QWidget* _viewportWidget;

	QComboBox* _moveSpeedCombo = nullptr;
	QComboBox* _rotSpeedCombo = nullptr;
	QComboBox* _iffCombo = nullptr;
	QToolButton* _pivotButton = nullptr;
	std::array<QAction*, 3> _pivotActions{};  // one per PivotMode, in PivotMode order
	QAction* _transformSectionAnchor = nullptr;
	QLabel* _modeLabel = nullptr;
	std::array<QLabel*, 3> _axisLabels{};
	std::array<QDoubleSpinBox*, 3> _boxes{};
	QLabel* _radiusLabel = nullptr;
	QComboBox* _layerCombo = nullptr;

	Edit _edit;
	std::function<void(int, double)> _applyHandler;
	std::function<void(int)> _iffHandler;
	std::function<void(const SCP_string&)> _layerHandler;
	const QObject* _tabFocused = nullptr;  // the control the user reached with Tab or Shift+Tab, if it has the focus
	bool _layersChanged = true;  // rebuild the layer list only when the layers change
	bool _iffPopulated = false;  // the IFF list fills later, because the tables load after the toolbar
	PivotMode _pivotMove = PivotMode::Group;    // the pivot preference in move mode
	PivotMode _pivotRotate = PivotMode::Group;  // the pivot preference in rotate mode
	int _cachedMode = -1;        // -1 forces the restore of the pivot preference at the first update
	double _boxLimit = 0.0;      // the range of the boxes. 0 forces setRange() at the first update.
};

} // namespace fso::fred
