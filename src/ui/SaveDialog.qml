/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
// Where to save what was just taken: the desktop's own dialog.

import QtCore
import QtQuick
import QtQuick.Dialogs

FileDialog {
    id: dialog
    required property Monitor monitor
    required property Look look
    property string kind // what the file is called
    property string suffix

    signal chosen(url file)

    fileMode: FileDialog.SaveFile
    defaultSuffix: suffix
    function ask() {
        selectedFile = currentFolder + "/" + kind + " " + Qt.formatDateTime(new Date(), "yyyy-MM-dd HH.mm.ss") + "." + suffix;
        open();
    }
    onAccepted: chosen(selectedFile)
}
