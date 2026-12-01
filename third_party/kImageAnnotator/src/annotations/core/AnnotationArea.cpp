/*
 * Copyright (C) 2018 Damir Porobic <damir.porobic@gmx.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "AnnotationArea.h"
#include "src/annotations/items/AnnotationText.h"
#include "src/annotations/items/AnnotationTextPointer.h"

#include <QGraphicsView>

#include <cmath>

namespace kImageAnnotator {

AnnotationArea::AnnotationArea(
		Config *config,
		AbstractSettingsProvider *settingsProvider,
		IDevicePixelRatioScaler *devicePixelRatioScaler,
		ZoomValueProvider *zoomValueProvider,
		AnnotationItemClipboard *itemClipboard,
		QWidget *parent) :
	QGraphicsScene(parent),
	mUndoStack(new UndoStack),
	mBackgroundImage(nullptr),
	mCurrentItem(nullptr),
	mZoomValueProvider(zoomValueProvider),
	mUndoAction(nullptr),
	mRedoAction(nullptr),
	mConfig(config),
	mKeyHelper(new KeyHelper),
	mSettingsProvider(settingsProvider),
	mItemModifier(new AnnotationItemModifier(zoomValueProvider)),
	mPropertiesFactory(new AnnotationPropertiesFactory(config, mSettingsProvider)),
	mItemFactory(new AnnotationItemFactory(mPropertiesFactory, mSettingsProvider, mConfig)),
	mItems(new QList<AbstractAnnotationItem *>()),
	mItemClipboard(itemClipboard),
	mDevicePixelRatioScaler(devicePixelRatioScaler),
	mCanvasColor(config->canvasColor())
{
	Q_ASSERT(mSettingsProvider != nullptr);
	Q_ASSERT(mConfig != nullptr);

	addItem(mItemModifier);

	connect(mItemModifier, &AnnotationItemModifier::newCommand, mUndoStack, &UndoStack::push);
	connect(mItemModifier, &AnnotationItemModifier::itemsSelected, this, &AnnotationArea::itemsSelected);
	connect(mItemModifier, &AnnotationItemModifier::itemsDeselected, this, &AnnotationArea::itemsDeselected);
	connect(mItemModifier, &AnnotationItemModifier::itemModified, this, &AnnotationArea::imageChanged);
	connect(mUndoStack, &UndoStack::indexChanged, this, &AnnotationArea::update);
	connect(mKeyHelper, &KeyHelper::deleteReleased, this, &AnnotationArea::deleteSelectedItems);
	connect(mKeyHelper, &KeyHelper::escapeReleased, mItemModifier, &AnnotationItemModifier::clear);

	connect(mKeyHelper, &KeyHelper::undoPressed, mUndoStack, &UndoStack::undo);
	connect(mKeyHelper, &KeyHelper::redoPressed, mUndoStack, &UndoStack::redo);
}

AnnotationArea::~AnnotationArea()
{
	// Clearing the undo stack on its way out says its index changed; the
	// selection must not be updated then, half of the editor being gone.
	disconnect(mUndoStack, nullptr, this, nullptr);
	delete mPropertiesFactory;
	delete mItemFactory;
	delete mItems;
	delete mKeyHelper;
	delete mUndoStack;
	delete mItemModifier;
	delete mItemClipboard;
	delete mDevicePixelRatioScaler;
}

void AnnotationArea::loadImage(const QPixmap &image)
{
	if (image.isNull()) {
		return;
	}

	resetAnnotationArea();
	replaceBackgroundImage(image);
	imageEffectChanged(mSettingsProvider->effect());
	updateViewCursors(mSettingsProvider->toolType());
}

void AnnotationArea::insertImageItem(const QPointF &position, const QPixmap &image)
{
	auto imageItem = mItemFactory->create(position, image);
	mUndoStack->push(new AddCommand(imageItem, this));
	toolChanged(mSettingsProvider->toolType());
}

namespace {

// Glimpse: the image, smoothed where it is shown smaller than its pixels.
// Picking every n-th row instead drops one-pixel lines, such as the bars of
// text, in whole stretches of the image. Shown at its pixels or larger, it
// stays sharp.
class BackgroundImageItem : public QGraphicsPixmapItem
{
public:
	using QGraphicsPixmapItem::QGraphicsPixmapItem;

	void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override
	{
		// Per view, as each is zoomed: set on the painter, not on the item.
		const auto deviceScale = painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0;
		const auto scale = std::sqrt(std::abs(painter->worldTransform().determinant())) * deviceScale;
		painter->setRenderHint(QPainter::SmoothPixmapTransform, scale < 0.999);
		painter->drawPixmap(offset(), pixmap());
	}
};

} // namespace

void AnnotationArea::replaceBackgroundImage(const QPixmap &image)
{
	auto backgroundImage = new BackgroundImageItem(image);
	addItem(backgroundImage);
	mBackgroundImage = QSharedPointer<QGraphicsPixmapItem>(backgroundImage);
	setSceneRect(QRect());
}

QImage AnnotationArea::image()
{
	if (mBackgroundImage == nullptr) {
		return {};
	}

	mItemModifier->clear();
	
	setSceneRect(canvasRect());
	auto sceneRect = this->sceneRect().toRect();
	QImage image(sceneRect.size(), QImage::Format_ARGB32_Premultiplied);
	image.fill(mCanvasColor);

	QPainter painter(&image);
	painter.setRenderHint(QPainter::Antialiasing);
	render(&painter, QRectF(), sceneRect);

	setSceneRect(QRect()); // Reset scene rect

	return image;
}

QAction *AnnotationArea::undoAction()
{
	if(mUndoAction == nullptr) {
		mUndoAction = mUndoStack->createUndoAction(this);
	}
	return mUndoAction;
}

QAction *AnnotationArea::redoAction()
{
	if(mRedoAction == nullptr) {
		mRedoAction = mUndoStack->createRedoAction(this);
	}
	return mRedoAction;
}

void AnnotationArea::addAnnotationItem(AbstractAnnotationItem *item)
{
	mItems->prepend(item);
	addItem(item);

	emit imageChanged();
}

void AnnotationArea::removeAnnotationItem(AbstractAnnotationItem *item)
{
	removeItem(item);
	mItems->removeOne(item);

	emit imageChanged();
}

void AnnotationArea::crop(const QRectF &rect)
{
	auto scaledRect = mDevicePixelRatioScaler->scale(rect);
	mUndoStack->push(new CropCommand(mBackgroundImage.data(), scaledRect, this));

	emit imageChanged();
}

void AnnotationArea::scale(const QSize &size)
{
	mUndoStack->push(new ScaleCommand(mBackgroundImage.data(), size, this));

	emit imageChanged();
}

void AnnotationArea::rotate(qreal angel)
{
	mUndoStack->push(new RotateCommand(mBackgroundImage.data(), angel, this));

	emit imageChanged();
}

void AnnotationArea::flip(FlipDirection direction)
{
	mUndoStack->push(new FlipCommand(mBackgroundImage.data(), direction));

	emit imageChanged();
}

void AnnotationArea::clearSelection()
{
	mItemModifier->clear();
	QGraphicsScene::clearSelection();
}

void AnnotationArea::itemSettingsChanged()
{
	// Text being edited takes the settings: the selected part of it, where
	// some is selected (text boxes only), else all of it.
	for (auto graphicsItem : items()) {
		if (auto text = dynamic_cast<AnnotationText *>(graphicsItem); text != nullptr && text->isEditing()) {
			auto properties = mPropertiesFactory->create(text->toolType());
			if (!text->formatSelection(properties.staticCast<AnnotationTextProperties>())) {
				mUndoStack->push(new ChangePropertiesCommand(text, properties));
			}
			emit imageChanged();
			return;
		}
		if (auto pointer = dynamic_cast<AnnotationTextPointer *>(graphicsItem); pointer != nullptr && pointer->isEditing()) {
			mUndoStack->push(new ChangePropertiesCommand(pointer, mPropertiesFactory->create(pointer->toolType())));
			return;
		}
	}

	auto selectedItems = mItemModifier->selectedItems();
	if(selectedItems.count() == 1 && mSettingsProvider->toolType() == Tools::Select) {
		auto item = selectedItems.first();
		auto properties = mPropertiesFactory->create(item->toolType());
		mUndoStack->push(new ChangePropertiesCommand(item, properties));
	}
}

void AnnotationArea::showEditedTextSettings() const
{
	for (auto graphicsItem : items()) {
		if (auto text = dynamic_cast<AnnotationText *>(graphicsItem); text != nullptr && text->isEditing()) {
			mSettingsProvider->showEditedText(text, text->fontAtCaret(), text->colorAtCaret());
			return;
		}
		if (auto pointer = dynamic_cast<AnnotationTextPointer *>(graphicsItem); pointer != nullptr && pointer->isEditing()) {
			const auto properties = pointer->textProperties();
			mSettingsProvider->showEditedText(pointer, properties->font(), properties->textColor());
			return;
		}
	}
}

void AnnotationArea::keyReleaseEvent(QKeyEvent *event)
{
	QGraphicsScene::keyReleaseEvent(event);
	// The caret or the selection may have moved.
	showEditedTextSettings();
}

void AnnotationArea::numberToolSeedChanged(int numberToolSeed)
{
	mItemFactory->setNumberToolSeed(numberToolSeed);
}

int AnnotationArea::numberToolSeed() const
{
	return mItemFactory->numberToolSeed();
}

void AnnotationArea::imageEffectChanged(ImageEffects effect)
{
	auto graphicsEffect = ImageEffectFactory::create(effect);
	mBackgroundImage->setGraphicsEffect(graphicsEffect);

	emit imageChanged();
}

void AnnotationArea::setCanvasRect(const QRectF &rect)
{
	mCanvasRect = rect;
}

QRectF AnnotationArea::canvasRect() const
{
	if(!isCustomCanvasRect()) {
		auto backgroundImageRect = mBackgroundImage->graphicsEffect()->boundingRect();
		return annotationItemsBoundingRect().united(backgroundImageRect);
	} else {
		return mCanvasRect;
	}
}

bool AnnotationArea::isCustomCanvasRect() const
{
	return !mCanvasRect.isNull();
}

void AnnotationArea::setCanvasColor(const QColor &color)
{
	mCanvasColor = color;
}

QColor AnnotationArea::canvasColor() const
{
	return mCanvasColor;
}

void AnnotationArea::modifyCanvas(const QRectF &canvasRect, const QColor &color)
{
	mUndoStack->push(new ModifyCanvasCommand(canvasRect, color, this));

	emit imageChanged();
}

double AnnotationArea::zoomValue() const
{
	return mZoomValueProvider->zoomValue();
}

QRectF AnnotationArea::backgroundImageRect() const
{
	return mBackgroundImage->boundingRect();
}

void AnnotationArea::cut(const QRectF &rect)
{
	auto scaledRect = mDevicePixelRatioScaler->scale(rect);
	mUndoStack->push(new CutCommand(mBackgroundImage.data(), scaledRect, this));

	emit imageChanged();
}

void AnnotationArea::keyPressed(QKeyEvent *keyEvent)
{
	mKeyHelper->keyPress(keyEvent);
}

void AnnotationArea::keyReleased(QKeyEvent *keyEvent)
{
	mKeyHelper->keyRelease(keyEvent);
}

void AnnotationArea::update()
{
	mItemModifier->updateSelection();
	QGraphicsScene::update();
}

void AnnotationArea::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		if (mSettingsProvider->toolType() == Tools::Select) {
			mItemModifier->handleMousePress(event->scenePos(), mItems, mKeyHelper->isControlPressed());
		} else if (mItemModifier->isOnSelection(event->scenePos())) {
			// A curve stays selected under its own tool once drawn, to be
			// bent at once: a press on it or its handles adjusts it.
			mAdjustingSelection = true;
			mItemModifier->handleMousePress(event->scenePos(), mItems, mKeyHelper->isControlPressed());
		} else if (editTextAt(event->scenePos())) {
			// Glimpse: a click on text with a text tool edits that text; the
			// press, passed on below, puts the caret where it was.
		} else {
			mItemModifier->clear();
			addItemAtPosition(event->scenePos());
		}
	}

	QGraphicsScene::mousePressEvent(event);
}

bool AnnotationArea::editTextAt(const QPointF &position)
{
	const auto tool = mSettingsProvider->toolType();
	if (tool != Tools::Text && tool != Tools::TextPointer && tool != Tools::TextArrow) {
		return false;
	}
	// The topmost text there: later items lie above earlier ones. Anywhere in
	// its box, or a little around it (as many screen pixels at any zoom):
	// text is hard to hit exactly.
	const auto zoom = zoomValue() > 0 ? zoomValue() : 1.0;
	const auto reach = 8.0 / zoom;
	for (auto it = mItems->crbegin(); it != mItems->crend(); ++it) {
		auto editableItem = dynamic_cast<EditableItem *>(*it);
		if (editableItem != nullptr
			&& (*it)->sceneBoundingRect().adjusted(-reach, -reach, reach, reach).contains(position)) {
			mItemModifier->clear();
			editableItem->enableEditing();
			showEditedTextSettings();
			return true;
		}
	}
	return false;
}

void AnnotationArea::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
	if (event->buttons() == Qt::LeftButton) {
		if (mCurrentItem) {
			addPointToCurrentItem(event->scenePos());
		} else {
			mItemModifier->handleMouseMove(event->scenePos(), mKeyHelper->isControlPressed() || mKeyHelper->isShiftPressed());
		}
	}

	QGraphicsScene::mouseMoveEvent(event);
}

void AnnotationArea::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		if (mSettingsProvider->toolType() == Tools::Select || mAdjustingSelection) {
			mItemModifier->handleMouseRelease(mItems);
		}
		mAdjustingSelection = false;
		finishDrawingItem(event->scenePos());
	}

	QGraphicsScene::mouseReleaseEvent(event);
	// Glimpse: the caret or the selection in the text being edited may have
	// moved.
	showEditedTextSettings();
}

void AnnotationArea::finishDrawingItem(const QPointF &pos)
{
	if(mCurrentItem != nullptr) {
		mCurrentItem->finish();

		auto isSelectToolAfterDrawingEnabled = mConfig->switchToSelectToolAfterDrawingItem() && mConfig->selectItemAfterDrawing();

		if (mCurrentItem->requiresSelectionAfterCreation() || isSelectToolAfterDrawingEnabled) {
			mItemModifier->selectItem(mCurrentItem);
		} else if (mConfig->switchToSelectToolAfterDrawingItem()) {
			mSettingsProvider->activateSelectTool();
		}
		mCurrentItem = nullptr;
	}
}

QRectF AnnotationArea::annotationItemsBoundingRect() const
{
	QRectF boundingRect;
	for(auto item : *mItems) {
		boundingRect = boundingRect.united(item->sceneBoundingRect());
	}
	return boundingRect;
}

void AnnotationArea::mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event)
{
	// A double-click on a selected curve adds a bend point there, or removes
	// the one it is on.
	if (event->button() == Qt::LeftButton) {
		if (auto curve = selectedCurve(); curve != nullptr && editCurveBendsAt(curve, event->scenePos())) {
			return;
		}
	}
	if (event->button() == Qt::LeftButton && mSettingsProvider->toolType() == Tools::Select) {
		mItemModifier->handleMouseDoubleClick(event->scenePos(), mItems);
	} else if (event->button() == Qt::LeftButton && editTextAt(event->scenePos())) {
		// Glimpse: with a text tool, the text selects the word clicked twice.
		QGraphicsScene::mouseDoubleClickEvent(event);
	}
}

AbstractAnnotationCurve *AnnotationArea::selectedCurve() const
{
	const auto items = mItemModifier->selectedItems();
	return items.size() == 1 ? dynamic_cast<AbstractAnnotationCurve *>(items.first()) : nullptr;
}

bool AnnotationArea::editCurveBendsAt(AbstractAnnotationCurve *curve, const QPointF &scenePos)
{
	// The curve's points are in its own coordinates, turned or not.
	const QPointF pos = curve->mapFromScene(scenePos);
	// In scene units: what is a few pixels on screen at this zoom.
	const qreal zoom = mZoomValueProvider != nullptr ? mZoomValueProvider->zoomValue() : 1.0;
	const qreal reach = 8 / zoom;
	for (int i = 2; i < 2 + curve->bendCount(); ++i) {
		if (QLineF(curve->pointAt(i), pos).length() <= reach) {
			if (auto bends = curve->bendsWithoutPoint(i)) {
				mUndoStack->push(new CurveBendsCommand(curve, *bends));
				return true;
			}
		}
	}
	if (auto bends = curve->bendsWithPointAt(pos, reach + curve->properties()->width() / 2.0)) {
		mUndoStack->push(new CurveBendsCommand(curve, *bends));
		return true;
	}
	return false;
}

void AnnotationArea::contextMenuEvent(QGraphicsSceneContextMenuEvent *event)
{
	finishDrawingItem(event->scenePos());

	mItemModifier->handleSelectionAt(event->scenePos(), mItems, mKeyHelper->isControlPressed());
	auto selectedItems = mItemModifier->selectedItems();

	AnnotationContextMenu contextMenu;
	auto isMenuOverItem = !selectedItems.isEmpty();
	contextMenu.setOverItem(isMenuOverItem);
	contextMenu.setPastEnabled(mItemClipboard->isNotEmpty());
	contextMenu.setEditVisible(selectedEditableItem() != nullptr);
	AnnotationItemArranger itemArranger(selectedItems, mItems);
	connect(&itemArranger, &AnnotationItemArranger::newCommand, mUndoStack, &UndoStack::push);
	connect(&contextMenu, &AnnotationContextMenu::bringToFront, &itemArranger, &AnnotationItemArranger::bringToFront);
	connect(&contextMenu, &AnnotationContextMenu::bringForward, &itemArranger, &AnnotationItemArranger::bringForward);
	connect(&contextMenu, &AnnotationContextMenu::sendBackward, &itemArranger, &AnnotationItemArranger::sendBackward);
	connect(&contextMenu, &AnnotationContextMenu::sendToBack, &itemArranger, &AnnotationItemArranger::sendToBack);
	connect(&contextMenu, &AnnotationContextMenu::copy, [this](const QPointF &position) { mItemClipboard->copyItems(position, mItemModifier); } );
	connect(&contextMenu, &AnnotationContextMenu::paste, this, &AnnotationArea::pasteCopiedItems);
	connect(&contextMenu, &AnnotationContextMenu::erase, this, &AnnotationArea::deleteSelectedItems);
	connect(&contextMenu, &AnnotationContextMenu::edit, this, &AnnotationArea::enableEditing);

	contextMenu.exec(event->screenPos());
}

void AnnotationArea::addItemAtPosition(const QPointF &position)
{
	mCurrentItem = mItemFactory->create(position);
	mUndoStack->push(new AddCommand(mCurrentItem, this));
}

void AnnotationArea::addPointToCurrentItem(const QPointF &position)
{
	// Shift (or Ctrl, as before) keeps shapes regular: squares, circles,
	// equilateral triangles, lines at multiples of 45°.
	mCurrentItem->addPoint(position, mKeyHelper->isControlPressed() || mKeyHelper->isShiftPressed());
}

void AnnotationArea::toolChanged(Tools toolType)
{
	auto isSelectTool = toolType == Tools::Select;

	for (auto item : *mItems) {
		if (isSelectTool) {
			item->setCursor(CursorHelper::movableCursor());
		} else {
			item->unsetCursor();
		}
	}

	if (!isSelectTool) {
		mItemModifier->clear();
	}
	updateViewCursors(toolType);
}

void AnnotationArea::updateViewCursors(Tools toolType)
{
	// Glimpse: the pointer says what a click does: an I-beam to place text,
	// a crosshair to draw; the arrow only where items are picked (Select).
	for (auto view : views()) {
		if (!view->inherits("kImageAnnotator::AnnotationView")) {
			continue; // the rotate and scale previews show the scene too
		}
		if (toolType == Tools::Select) {
			view->viewport()->unsetCursor();
		} else if (toolType == Tools::Text) {
			view->viewport()->setCursor(Qt::IBeamCursor);
		} else {
			view->viewport()->setCursor(Qt::CrossCursor);
		}
	}
}

void AnnotationArea::resetAnnotationArea()
{
	removeAllItems();
	mItemModifier->clear();
	mUndoStack->clear();
	mItemFactory->reset();
	mKeyHelper->reset();
}

void AnnotationArea::removeAllItems()
{
	for (auto item : *mItems) {
		removeAnnotationItem(item);
	}
}

void AnnotationArea::deleteSelectedItems()
{
	auto selectedItems = mItemModifier->selectedItems();
	mItemModifier->clear();
	mUndoStack->push(new DeleteCommand(selectedItems, this));
	if (mSettingsProvider->toolType() == Tools::Select) {
		mSettingsProvider->activateSelectTool();
	}
}

void AnnotationArea::pasteCopiedItems(const QPointF &position)
{
	auto copiedItems = mItemClipboard->copiedItemsWithOffset();
	mUndoStack->push(new PasteCommand(copiedItems, position, mItemFactory, this));
}

void AnnotationArea::enableEditing()
{
    auto editableItem = selectedEditableItem();
    if(editableItem != nullptr) {
        mItemModifier->clear();
        editableItem->enableEditing();
        itemsDeselected();
    }
}

EditableItem* AnnotationArea::selectedEditableItem() const
{
    auto selectedItems = mItemModifier->selectedItems();
    return selectedItems.length() != 1 ? nullptr : dynamic_cast<EditableItem *>(selectedItems[0]);
}

void AnnotationArea::itemsSelected(const QList<AbstractAnnotationItem *> &items) const
{
	if(items.count() != 1) {
		mSettingsProvider->activateSelectTool();
		return;
	}
	auto item = items.first();
	mSettingsProvider->editItem(item);
}

void AnnotationArea::itemsDeselected()
{
	mSettingsProvider->activateSelectTool();
}

void AnnotationArea::dragMoveEvent(QGraphicsSceneDragDropEvent *event)
{
	Q_UNUSED(event)

	// Overriding default dragMoveEvent in order to accept drops without items under them
}

} // namespace kImageAnnotator
