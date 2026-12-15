/****************************************************************************
**
** This file is part of the LibreCAD project, a 2D CAD program
**
** Copyright (C) 2026 LibreCAD.org
**
** This file is free software; you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation; either version 2 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program; if not, write to the Free Software
** Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
**
**********************************************************************/

#include "qc_actiongetpickorwindow.h"

#include <QKeyEvent>
#include <QMouseEvent>

#include "lc_graphicviewport.h"
#include "rs_entity.h"
#include "rs_entitycontainer.h"
#include "rs_layer.h"
#include "rs_selection.h"

namespace {
    // cursor travel (in pixels) which turns a click into a selection box
    constexpr double g_dragThreshold = 10.0;

    bool isPickable(const RS_Entity *e) {
        return e != nullptr && e->isVisible() && (e->getLayer() == nullptr || !e->getLayer()->isLocked());
    }
}

QC_ActionGetPickOrWindow::QC_ActionGetPickOrWindow(LC_ActionContext *actionContext, const QList<RS2::EntityType> &types)
    : LC_OverlayBoxAction("Get Pick Or Window", actionContext, RS2::ActionNone)
    , m_types(types)
    , m_message(tr("Select objects:")) {
}

QC_ActionGetPickOrWindow::~QC_ActionGetPickOrWindow() = default;

void QC_ActionGetPickOrWindow::init(int status) {
    LC_OverlayBoxAction::init(status);
    if (status == 0) {
        commandMessage(m_message);
    }
    updateMouseButtonHints();
}

RS2::CursorType QC_ActionGetPickOrWindow::doGetMouseCursor([[maybe_unused]] int status) {
    return RS2::SelectCursor;
}

void QC_ActionGetPickOrWindow::updateMouseButtonHints() {
    if (m_completed) {
        updateMouseWidget();
    } else {
        updateMouseWidget(m_message, hasSelection() ? tr("Done") : tr("Cancel"));
    }
}

bool QC_ActionGetPickOrWindow::hasSelection() const {
    for (const RS_Entity *e : *getContainer()) {
        if (e->isSelected() && e->isVisible() && m_types.contains(e->rtti())) {
            return true;
        }
    }
    return false;
}

void QC_ActionGetPickOrWindow::complete(bool canceled) {
    m_canceled = canceled;
    m_completed = true;
    deletePreview();
    updateMouseButtonHints();
    finish(false);
}

void QC_ActionGetPickOrWindow::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton) {
        m_boxCorner1 = toGraph(e);
        m_inBoxSelection = false;
    } else {
        LC_OverlayBoxAction::mousePressEvent(e);
    }
}

void QC_ActionGetPickOrWindow::onMouseMoveEvent([[maybe_unused]] int status, LC_MouseEvent *e) {
    const RS_Vector mouse = e->graphPoint;
    if (m_boxCorner1.valid && m_viewport->toGuiDX(m_boxCorner1.distanceTo(mouse)) > g_dragThreshold) {
        m_inBoxSelection = true;
    }
    if (m_inBoxSelection) {
        drawOverlayBox(m_boxCorner1, mouse);
        return;
    }
    // The type-filtered lookup scans the whole drawing, too slow for every mouse move
    RS_Entity *hovered = catchEntityByEvent(e, RS2::ResolveNone);
    if (isPickable(hovered) && m_types.contains(hovered->rtti())) {
        highlightHover(hovered);
    }
}

void QC_ActionGetPickOrWindow::onMouseLeftButtonRelease([[maybe_unused]] int status, LC_MouseEvent *e) {
    if (!m_boxCorner1.valid) {
        // the button was pressed before this action was started
        return;
    }

    RS_Selection selection(*getContainer(), m_viewport);
    if (m_inBoxSelection) {
        deletePreview();
        const RS_Vector ucsP1 = toUCS(m_boxCorner1);
        const RS_Vector ucsP2 = toUCS(e->graphPoint);
        const bool crossing = (ucsP1.x > ucsP2.x) || e->isControl;

        RS_Vector wcsP1, wcsP2;
        m_viewport->worldBoundingBox(ucsP1, ucsP2, wcsP1, wcsP2);
        selection.selectWindow(m_types, wcsP1, wcsP2, !e->isShift, crossing);
    } else {
        RS_Entity *picked = catchEntityByEvent(e, m_types, RS2::ResolveNone);
        if (isPickable(picked)) {
            selection.selectSingle(picked);
        }
    }
    updateSelectionWidget();

    m_inBoxSelection = false;
    m_boxCorner1.valid = false;
    invalidateSnapSpot();
    updateMouseButtonHints();
}

void QC_ActionGetPickOrWindow::onMouseRightButtonRelease([[maybe_unused]] int status, [[maybe_unused]] LC_MouseEvent *e) {
    complete(!hasSelection());
}

void QC_ActionGetPickOrWindow::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
        case Qt::Key_Escape:
            complete(true);
            e->accept();
            break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            // nothing picked yet: keep waiting instead of silently ending
            if (hasSelection()) {
                complete(false);
            }
            e->accept();
            break;
        default:
            LC_OverlayBoxAction::keyPressEvent(e);
            break;
    }
}
