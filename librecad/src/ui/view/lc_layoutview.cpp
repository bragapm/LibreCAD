#include "lc_layoutview.h"
#include "lc_layoutviewrenderer.h"
#include "rs_graphic.h"
#include "rs_blocklist.h"
#include "rs_block.h"
#include "lc_viewport.h"
#include "lc_actiondrawviewport.h"
#include "lc_actioncontext.h"
#include "lc_graphicviewport.h"
#include <QMenu>
#include <QAction>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include "rs_painter.h"
#include "rs_debug.h"
#include "rs_actionselectsingle.h"
#include "rs_eventhandler.h"
#include "rs_selection.h"
#include <cmath>

LC_LayoutView::LC_LayoutView(QWidget* parent, RS_Document* doc, LC_ActionContext* actionContext)
    : QG_GraphicView(parent, doc, actionContext)
    , m_layoutActionContext(actionContext)
    , m_document(doc) {
    bindPaperSpace();
    if (m_paperSpace) {
        m_layoutActionContext->setEntityContainer(m_paperSpace);
    }
}

/**
 * Makes the view show the paper space block of the document, creating the block if it is missing.
 * Loading a file or template replaces all blocks, so this has to be repeated after that.
 */
void LC_LayoutView::bindPaperSpace() {
    auto* graphic = dynamic_cast<RS_Graphic*>(m_document);
    if (graphic == nullptr) return;

    RS_Block* paperSpace = graphic->findBlock("*Paper_Space");
    if (paperSpace == nullptr) {
        paperSpace = new RS_Block(graphic, RS_BlockData("*Paper_Space", RS_Vector(0,0), false));
        graphic->addBlock(paperSpace);
    }
    if (paperSpace != m_paperSpace) {
        m_activeViewport = nullptr; // belonged to the previous block
        m_isPanning = false;
        m_paperSpace = paperSpace;
        setContainer(m_paperSpace);
    }
}

LC_LayoutView::~LC_LayoutView() = default;

void LC_LayoutView::initView() {
    // Call parent initView first
    QG_GraphicView::initView();
    if (getViewPort()) {
        getViewPort()->setZoomDelegate(this);
    }

    // Set up the right-click context menu for layout paper space
    auto* rightClickMenu = new QMenu(this);
    auto* addViewportAction = new QAction(tr("Add Viewport"), this);

    connect(addViewportAction, &QAction::triggered, this, [this]() {
        // Start the viewport drawing action
        auto action = std::make_shared<LC_ActionDrawViewport>(m_layoutActionContext);
        setCurrentAction(action);
    });

    rightClickMenu->addAction(addViewportAction);
    setMenu("Right-Click", rightClickMenu);
}

void LC_LayoutView::createViewRenderer() {
    setRenderer(std::make_unique<LC_LayoutViewRenderer>(getViewPort(), this, this));
}

void LC_LayoutView::setDrawingMode(RS2::DrawingMode m) const {
    auto layoutRenderer = dynamic_cast<LC_LayoutViewRenderer *>(getRenderer());
    if (layoutRenderer != nullptr) {
        layoutRenderer->setDrawingMode(m);
    }
}

RS2::DrawingMode LC_LayoutView::getDrawingMode() const {
    auto layoutRenderer = dynamic_cast<LC_LayoutViewRenderer *>(getRenderer());
    if (layoutRenderer != nullptr) {
        return layoutRenderer->getDrawingMode();
    }
    return RS2::DrawingMode::ModeFull;
}


// ──────────────────────────────────────────────────────────────────────────
// Activate / deactivate viewport on double-click
// ──────────────────────────────────────────────────────────────────────────

// Forward declaration (defined below)
static bool isInsideViewport(const RS_Vector& pt, LC_Viewport* vp);

void LC_LayoutView::validateActiveViewport() {
    if (m_activeViewport && (m_activeViewport->isUndone() || !m_activeViewport->isVisible())) {
        m_activeViewport->setActive(false);
        m_activeViewport = nullptr;
        m_isPanning = false;
        m_layoutActionContext->setEntityContainer(m_paperSpace);
        redraw();
    }
}

void LC_LayoutView::executeWithModelSpaceTransform(QMouseEvent* e, const std::function<void()>& func) {
    validateActiveViewport();
    if (!m_activeViewport) {
        func();
        return;
    }

    LC_GraphicViewport* vport = getViewPort();
    RS_Vector mousePaper = vport->toUCSFromGui(e->position().x(), e->position().y());

    if (!isInsideViewport(mousePaper, m_activeViewport)) {
        func();
        return;
    }

    // Apply the active viewport projection so snapping and drawing map directly to the model coordinates
    RS_Vector oldFactor = vport->getFactor();
    int oldOffsetX = vport->getOffsetX();
    int oldOffsetY = vport->getOffsetY();

    RS_Vector c1 = m_activeViewport->getCorner1();
    RS_Vector c2 = m_activeViewport->getCorner2();
    RS_Vector vpCenter = (c1 + c2) * 0.5;

    double vpScale = m_activeViewport->getModelScale();
    RS_Vector modelCenter = m_activeViewport->getModelCenter();

    double effFactor = vpScale * oldFactor.x;
    int effOffsetX = std::round((vpCenter.x - vpScale * modelCenter.x) * oldFactor.x + oldOffsetX);
    int effOffsetY = std::round((vpCenter.y - vpScale * modelCenter.y) * oldFactor.y + oldOffsetY);

    vport->justSetOffsetAndFactor(effOffsetX, effOffsetY, effFactor);

    func();

    vport->justSetOffsetAndFactor(oldOffsetX, oldOffsetY, oldFactor.x);
}

void LC_LayoutView::mousePressEvent(QMouseEvent* e) {
    validateActiveViewport();
    if (m_activeViewport) {
        RS_Vector mousePaper = getViewPort()->toUCSFromGui(e->position().x(), e->position().y());

        if (isInsideViewport(mousePaper, m_activeViewport)) {
            if (e->button() == Qt::MiddleButton) {
                m_isPanning = true;
                m_panLastPos = e->pos();
                e->accept();
                return;
            }
            
            // Forward event to base class but use Model Space coordinate mapping
            executeWithModelSpaceTransform(e, [&]() {
                QG_GraphicView::mousePressEvent(e);
            });
            return;
        } else {
            // Clicked outside active viewport -> deactivate it
            m_activeViewport->setActive(false);
            m_activeViewport = nullptr;
            m_layoutActionContext->setEntityContainer(m_paperSpace);
            redraw();
        }
    }

    QG_GraphicView::mousePressEvent(e);
}

void LC_LayoutView::mouseMoveEvent(QMouseEvent* e) {
    validateActiveViewport();
    if (m_isPanning && m_activeViewport) {
        QPoint delta = e->pos() - m_panLastPos;
        panActiveViewport(delta.x(), delta.y());
        m_panLastPos = e->pos();
        redraw(RS2::RedrawDrawing);
        e->accept();
        return;
    }
    
    executeWithModelSpaceTransform(e, [&]() {
        QG_GraphicView::mouseMoveEvent(e);
    });
}

void LC_LayoutView::mouseReleaseEvent(QMouseEvent* e) {
    validateActiveViewport();
    if (e->button() == Qt::MiddleButton && m_isPanning) {
        m_isPanning = false;
        e->accept();
        return;
    }
    
    executeWithModelSpaceTransform(e, [&]() {
        QG_GraphicView::mouseReleaseEvent(e);
    });
}

void LC_LayoutView::addEditEntityEntry(QMouseEvent* event, QMenu& menu) {
    // Call base class first to add the standard "Edit Entity"
    QG_GraphicView::addEditEntityEntry(event, menu);
    
    // Add Fixed Zoom if a viewport is active
    if (m_activeViewport) {
        menu.addSeparator();
        QMenu* zoomMenu = menu.addMenu(tr("Fixed Zoom"));
        
        auto addZoomAction = [&](const QString& text, double scale) {
            QAction* action = zoomMenu->addAction(text);
            connect(action, &QAction::triggered, this, [this, scale]() {
                if (m_activeViewport) {
                    m_activeViewport->setModelScale(scale);
                    m_activeViewport->setCustomView(true);
                    redraw(RS2::RedrawAll);
                }
            });
        };
        
        addZoomAction("1:10", 0.1);
        addZoomAction("1:5", 0.2);
        addZoomAction("1:2", 0.5);
        addZoomAction("1:1", 1.0);
        addZoomAction("2:1", 2.0);
        addZoomAction("5:1", 5.0);
        addZoomAction("10:1", 10.0);
    }
}

void LC_LayoutView::mouseDoubleClickEvent(QMouseEvent* e) {
    validateActiveViewport();
    executeWithModelSpaceTransform(e, [&]() {
        if (!m_activeViewport) {
            if (e->button() == Qt::LeftButton) {
                RS_Vector mousePaper = getViewPort()->toUCSFromGui(e->position().x(), e->position().y());
                RS_Block* paperSpace = dynamic_cast<RS_Block*>(getContainer());
                if (paperSpace) {
                    LC_Viewport* clickedViewport = nullptr;
                    for (auto* entity : *paperSpace) {
                        if (entity && entity->rtti() == RS2::EntityViewport) {
                            LC_Viewport* vp = dynamic_cast<LC_Viewport*>(entity);
                            if (vp && !vp->isUndone() && vp->isVisible() && isInsideViewport(mousePaper, vp)) {
                                clickedViewport = vp;
                                break;
                            }
                        }
                    }

                    if (m_activeViewport && m_activeViewport != clickedViewport) {
                        m_activeViewport->setActive(false);
                        m_isPanning = false;
                    }

                    if (clickedViewport) {
                        m_activeViewport = clickedViewport;
                        m_activeViewport->setActive(true);
                        m_layoutActionContext->setEntityContainer(m_document);
                        
                        if (!m_activeViewport->getData().isCustomView) {
                            zoomAuto();
                            m_activeViewport->setCustomView(true);
                        }
                        
                        qDebug() << "[LayoutView] Viewport activated.";
                        redraw(RS2::RedrawDrawing);
                        e->accept();
                        return;
                    } else {
                        m_activeViewport = nullptr;
                        m_layoutActionContext->setEntityContainer(m_paperSpace);
                        redraw();
                    }
                    e->accept();
                    return;
                }
            }
        }
        QG_GraphicView::mouseDoubleClickEvent(e);
    });
}

// ──────────────────────────────────────────────────────────────────────────
// Helpers: check if a paper-space point is inside a viewport
// ──────────────────────────────────────────────────────────────────────────

static bool isInsideViewport(const RS_Vector& pt, LC_Viewport* vp) {
    if (!vp) return false;
    RS_Vector c1 = vp->getCorner1();
    RS_Vector c2 = vp->getCorner2();
    double minX = std::min(c1.x, c2.x), maxX = std::max(c1.x, c2.x);
    double minY = std::min(c1.y, c2.y), maxY = std::max(c1.y, c2.y);
    return (pt.x >= minX && pt.x <= maxX && pt.y >= minY && pt.y <= maxY);
}

// ──────────────────────────────────────────────────────────────────────────
// Pan / zoom helpers that work directly on the LC_Viewport data
// ──────────────────────────────────────────────────────────────────────────

/**
 * Pan the model inside an active viewport by pixel deltas (dx, dy in screen pixels).
 *
 * The model-center shift in model units is:  -dx / effFactor, +dy / effFactor
 * (negative dx because right-drag should move the model left, i.e. view pans right)
 */
void LC_LayoutView::panActiveViewport(int dx, int dy) {
    if (!m_activeViewport) return;

    double paperFactorX = getViewPort()->getFactor().x;
    double paperFactorY = getViewPort()->getFactor().y; // positive, but Y is inverted in toUcsY formula
    double vpScale      = m_activeViewport->getModelScale();
    if (vpScale <= 1e-10) vpScale = 1.0;

    // effFactor in pixels per model unit (same for x and y since square pixels)
    double effFactorX = vpScale * paperFactorX;
    double effFactorY = vpScale * paperFactorY;
    if (effFactorX <= 1e-10 || effFactorY <= 1e-10) return;

    RS_Vector mc = m_activeViewport->getModelCenter();

    // In screen space: dx>0 = mouse moved right
    // In renderer:  effOffsetX = (vpCenter.x - vpScale*modelCenter.x)*paperFactor.x + paperOffsetX
    // When offsetX increases by dx, modelCenter.x decreases by dx/effFactorX
    mc.x -= dx / effFactorX;

    // In screen space: dy>0 = mouse moved down (screen Y increases downward)
    // To move the model down (following the mouse), modelCenter.y must increase.
    mc.y += dy / effFactorY;

    m_activeViewport->setModelCenter(mc);
    m_activeViewport->setCustomView(true);
}

/**
 * Zoom the model inside the active viewport, centred on the given screen pixel.
 * zoomFactor > 1 → zoom in, < 1 → zoom out.
 */
void LC_LayoutView::zoomActiveViewport(double zoomFactor, const QPointF& screenPt) {
    if (!m_activeViewport) return;

    LC_GraphicViewport* vport = getViewPort();
    double paperFactorX = vport->getFactor().x;
    double paperFactorY = vport->getFactor().y;
    double vpScale      = m_activeViewport->getModelScale();
    if (vpScale <= 1e-10) vpScale = 1.0;

    // Paper-space coordinate under the cursor using the same formula as toUCSFromGui
    double paperX = (screenPt.x() - vport->getOffsetX()) / paperFactorX;
    // toUcsY: -(uiY - height + offsetY) / factor.y
    double paperY = -(screenPt.y() - vport->getHeight() + vport->getOffsetY()) / paperFactorY;

    RS_Vector c1 = m_activeViewport->getCorner1();
    RS_Vector c2 = m_activeViewport->getCorner2();
    RS_Vector vpCenter = (c1 + c2) * 0.5;

    // cursor position relative to viewport centre in paper space, converted to model space
    double cursorModelX = m_activeViewport->getModelCenter().x + (paperX - vpCenter.x) / vpScale;
    double cursorModelY = m_activeViewport->getModelCenter().y + (paperY - vpCenter.y) / vpScale;

    double newScale = vpScale * zoomFactor;
    if (newScale < 1e-8) newScale = 1e-8;
    if (newScale > 1e8)  newScale = 1e8;

    // Adjust model center so cursor point stays at same screen position
    double newMcX = cursorModelX - (paperX - vpCenter.x) / newScale;
    double newMcY = cursorModelY - (paperY - vpCenter.y) / newScale;

    m_activeViewport->setModelScale(newScale);
    m_activeViewport->setModelCenter(RS_Vector(newMcX, newMcY));
    m_activeViewport->setCustomView(true);
}

void LC_LayoutView::zoomAuto(bool axis) {
    validateActiveViewport();
    if (m_activeViewport && m_document) {
        // Calculate the bounding box of the model
        m_document->calculateBorders();
        RS_Vector minPt = m_document->getMin();
        RS_Vector maxPt = m_document->getMax();
        
        if (minPt.valid && maxPt.valid) {
            RS_Vector c1 = m_activeViewport->getCorner1();
            RS_Vector c2 = m_activeViewport->getCorner2();
            
            double vpWidth = std::abs(c2.x - c1.x);
            double vpHeight = std::abs(c2.y - c1.y);
            
            double modWidth = maxPt.x - minPt.x;
            double modHeight = maxPt.y - minPt.y;
            
            // Avoid division by zero if model is empty or a single point
            if (modWidth < 1e-8) modWidth = 100.0;
            if (modHeight < 1e-8) modHeight = 100.0;
            
            double scaleX = vpWidth / modWidth;
            double scaleY = vpHeight / modHeight;
            double newScale = std::min(scaleX, scaleY) * 0.95; // 5% margin
            
            m_activeViewport->setModelScale(newScale);
            m_activeViewport->setModelCenter((minPt + maxPt) * 0.5);
            m_activeViewport->setCustomView(true);
            
            redraw(RS2::RedrawDrawing);
            return;
        }
    }
    
    // Fallback to normal layout auto zoom (Paper Space)
    QG_GraphicView::zoomAuto(axis);
}



void LC_LayoutView::wheelEvent(QWheelEvent* e) {
    validateActiveViewport();
    if (m_activeViewport) {
        RS_Vector mousePaper = getViewPort()->toUCSFromGui(
            static_cast<int>(e->position().x()),
            static_cast<int>(e->position().y()));

        if (isInsideViewport(mousePaper, m_activeViewport)) {
            double notches = e->angleDelta().y() / 120.0;
            double factor  = std::pow(1.2, notches);
            zoomActiveViewport(factor, e->position());
            redraw(RS2::RedrawDrawing);
            e->accept();
            return;
        }
    }
    QG_GraphicView::wheelEvent(e);
}

/**
 * Leaves the active viewport and clears the selection in both paper and model space, as
 * model entities could be selected through the viewport.
 */
void LC_LayoutView::switchToDefaultAction() {
    if (m_activeViewport) {
        m_activeViewport->setActive(false);
        m_activeViewport = nullptr;
        m_isPanning = false;
    }
    if (m_document) {
        RS_Selection(*m_document, getViewPort()).selectAll(false);
    }
    QG_GraphicView::switchToDefaultAction();
    m_layoutActionContext->setEntityContainer(m_paperSpace);
}

void LC_LayoutView::keyPressEvent(QKeyEvent* e) {
    validateActiveViewport();
    
    if (e->key() == Qt::Key_Escape) {
        // If not consumed by a running action, it reaches the main window, which calls switchToDefaultAction()
        QG_GraphicView::keyPressEvent(e);
        return;
    }

    if (m_activeViewport) {
        const int PAN_STEP = 20;
        switch (e->key()) {
            case Qt::Key_Left:  panActiveViewport(-PAN_STEP, 0); redraw(RS2::RedrawDrawing); e->accept(); return;
            case Qt::Key_Right: panActiveViewport( PAN_STEP, 0); redraw(RS2::RedrawDrawing); e->accept(); return;
            case Qt::Key_Up:    panActiveViewport(0, -PAN_STEP); redraw(RS2::RedrawDrawing); e->accept(); return;
            case Qt::Key_Down:  panActiveViewport(0,  PAN_STEP); redraw(RS2::RedrawDrawing); e->accept(); return;
            default: break;
        }
        e->accept();
        return;
    }
    QG_GraphicView::keyPressEvent(e);
}

void LC_LayoutView::keyReleaseEvent(QKeyEvent* e) {
    validateActiveViewport();
    if (m_activeViewport) {
        e->accept();
        return;
    }
    QG_GraphicView::keyReleaseEvent(e);
}

void LC_LayoutView::resizeEvent(QResizeEvent* event) {
    const bool pageFitted = isPageFitted();
    QG_GraphicView::resizeEvent(event);
    if (pageFitted) {
        handleZoomPage();
    }
    redraw();
}

// ──────────────────────────────────────────────────────────────────────────
// LC_ViewportZoomDelegate Implementation
// ──────────────────────────────────────────────────────────────────────────

bool LC_LayoutView::handleZoomIn(double f, const RS_Vector& /*center*/) {
    validateActiveViewport();
    if (!m_activeViewport) return false;
    double vpScale = m_activeViewport->getModelScale();
    double newScale = vpScale * f;
    if (newScale < 1e-8) newScale = 1e-8;
    if (newScale > 1e8)  newScale = 1e8;
    m_activeViewport->setModelScale(newScale);
    m_activeViewport->setCustomView(true);
    redraw(RS2::RedrawDrawing);
    return true;
}

bool LC_LayoutView::handleZoomOut(double f, const RS_Vector& /*center*/) {
    validateActiveViewport();
    if (!m_activeViewport) return false;
    double vpScale = m_activeViewport->getModelScale();
    double newScale = vpScale / f;
    if (newScale < 1e-8) newScale = 1e-8;
    if (newScale > 1e8)  newScale = 1e8;
    m_activeViewport->setModelScale(newScale);
    m_activeViewport->setCustomView(true);
    redraw(RS2::RedrawDrawing);
    return true;
}

bool LC_LayoutView::handleZoomPan(int dx, int dy) {
    validateActiveViewport();
    if (!m_activeViewport) return false;
    panActiveViewport(dx, dy);
    redraw(RS2::RedrawDrawing);
    return true;
}

bool LC_LayoutView::handleZoomWindow(const RS_Vector& v1, const RS_Vector& v2, bool /*keepAspectRatio*/) {
    validateActiveViewport();
    if (!m_activeViewport) return false;
    RS_Vector center = (v1 + v2) * 0.5;
    RS_Vector c1 = m_activeViewport->getCorner1();
    RS_Vector c2 = m_activeViewport->getCorner2();
    double vpPaperW = std::abs(c2.x - c1.x);
    double vpPaperH = std::abs(c2.y - c1.y);
    double modW = std::abs(v2.x - v1.x);
    double modH = std::abs(v2.y - v1.y);
    if (modW < 1e-8) modW = 100.0;
    if (modH < 1e-8) modH = 100.0;
    
    double scaleX = vpPaperW / modW;
    double scaleY = vpPaperH / modH;
    double newScale = std::min(scaleX, scaleY);
    
    m_activeViewport->setModelCenter(center);
    m_activeViewport->setModelScale(newScale);
    m_activeViewport->setCustomView(true);
    redraw(RS2::RedrawDrawing);
    return true;
}

bool LC_LayoutView::handleZoomAuto(bool axis, bool /*keepAspectRatio*/) {
    validateActiveViewport();
    if (m_activeViewport) {
        zoomAuto(axis);
        return true;
    }

    // Paper space: the paper should be visible together with everything placed on it
    RS_Graphic* graphic = getViewPort()->getGraphic();
    if (graphic == nullptr || m_paperSpace == nullptr) return false;
    m_paperSpace->calculateBorders();
    const RS_Vector min = RS_Vector::minimum(RS_Vector(0., 0.), m_paperSpace->getMin());
    const RS_Vector max = RS_Vector::maximum(graphic->getPaperSize(), m_paperSpace->getMax());
    return zoomToPaperArea(min, max);
}

/**
 * Shows the whole paper. In layout, the paper is drawn 1:1 with its lower left corner at (0,0), so
 * the print scale and insertion base of the model space must not be used there.
 */
bool LC_LayoutView::handleZoomPage() {
    RS_Graphic* graphic = getViewPort()->getGraphic();
    if (graphic == nullptr) return false;
    if (zoomToPaperArea(RS_Vector(0., 0.), graphic->getPaperSize())) {
        const LC_GraphicViewport* vport = getViewPort();
        m_fittedFactor = vport->getFactor().x;
        m_fittedOffsetX = vport->getOffsetX();
        m_fittedOffsetY = vport->getOffsetY();
    }
    return true;
}

/**
 * Fits the page the first time the layout is shown; later on, the zoom chosen by the user is kept.
 */
void LC_LayoutView::ensurePageFitted() {
    if (m_fittedFactor <= 0.0) {
        handleZoomPage();
    }
}

bool LC_LayoutView::isPageFitted() const {
    const LC_GraphicViewport* vport = getViewPort();
    return m_fittedFactor > 0.0
        && vport->getFactor().x == m_fittedFactor
        && vport->getOffsetX() == m_fittedOffsetX
        && vport->getOffsetY() == m_fittedOffsetY;
}

bool LC_LayoutView::zoomToPaperArea(const RS_Vector& min, const RS_Vector& max) {
    constexpr int BORDER = 30; // px, keeps the paper edges visible
    LC_GraphicViewport* vport = getViewPort();
    const RS_Vector size = max - min;
    if (!(size.x > 0.0) || !(size.y > 0.0)) return false;

    const int width = vport->getWidth();
    const int height = vport->getHeight();
    const double factor = std::min(std::max(width - 2 * BORDER, 1) / size.x,
                                   std::max(height - 2 * BORDER, 1) / size.y);
    const RS_Vector center = (min + max) * 0.5;
    vport->setOffsetAndFactor(static_cast<int>(std::lround(width * 0.5 - center.x * factor)),
                              static_cast<int>(std::lround(height * 0.5 - center.y * factor)),
                              factor);
    return true;
}

bool LC_LayoutView::handleZoomPrevious() {
    validateActiveViewport();
    if (!m_activeViewport) return false;
    return true; // We do not have previous zoom stack for active viewports yet, so just block paper space from zooming
}


