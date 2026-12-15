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

#ifndef QC_ACTIONGETPICKORWINDOW_H
#define QC_ACTIONGETPICKORWINDOW_H

#include <QList>
#include "lc_overlayboxaction.h"

/**
 * Interactive entity selection for plugins which accepts single clicks and
 * window/crossing boxes in the same mode, limited to the given entity types.
 *
 *  - click:             toggle the entity under the cursor
 *  - drag left->right:  select entities completely inside the box
 *  - drag right->left:  select entities inside or crossing the box
 *  - Shift+drag:        remove entities from the selection
 *  - Enter/Space/right click: accept, Esc: cancel
 */
class QC_ActionGetPickOrWindow : public LC_OverlayBoxAction {
    Q_OBJECT
public:
    QC_ActionGetPickOrWindow(LC_ActionContext *actionContext, const QList<RS2::EntityType> &types);
    ~QC_ActionGetPickOrWindow() override;

    void init(int status) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;

    void setMessage(const QString &msg) { m_message = msg; }
    bool isCompleted() const { return m_completed; }
    bool wasCanceled() const { return m_canceled; }

protected:
    RS2::CursorType doGetMouseCursor(int status) override;
    void onMouseMoveEvent(int status, LC_MouseEvent *e) override;
    void onMouseLeftButtonRelease(int status, LC_MouseEvent *e) override;
    void onMouseRightButtonRelease(int status, LC_MouseEvent *e) override;
    void updateMouseButtonHints() override;

private:
    bool hasSelection() const;
    void complete(bool canceled);

    QList<RS2::EntityType> m_types;
    QString m_message;
    RS_Vector m_boxCorner1{false};
    bool m_inBoxSelection = false;
    bool m_completed = false;
    bool m_canceled = false;
};

#endif // QC_ACTIONGETPICKORWINDOW_H
