pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Effects
import QtMultimedia

ApplicationWindow {
    id: win
    // main.cpp applies the native caption color before showing the window.
    visible: false
    width: 1200
    height: 800
    minimumWidth: 1000
    minimumHeight: 640
    font.family: "Segoe UI"
    title: (song.title ? song.title + " — " + song.artist + " · " : "") + "SoundBorn"
    property var b: backend
    property var cfg: b.settings
    property var song: b.current
    property int page: 0
    property int section: 0
    property int pl: -1
    property int genre: 0
    property var labels: ["Рекомендации", "Поиск", "Избранное", "Плейлисты", "Моя музыка", "Распознавание", "Настройки", "Очередь", "Похожие треки"]
    property var icons: ["wave", "search", "heart", "playlist", "music", "mic", "settings", "queue", "music"]
    property var themes: [
        {
            key: "graphite",
            name: "Графит",
            bg: "#12141b",
            side: "#0e1016",
            surface: "#1d202a",
            fg: "#f6f7fb"
        },
        {
            key: "midnight",
            name: "Полночь",
            bg: "#0b0e14",
            side: "#070a10",
            surface: "#151c2a",
            fg: "#e8efff"
        },
        {
            key: "amoled",
            name: "AMOLED",
            bg: "#000000",
            side: "#050505",
            surface: "#0e0e0e",
            fg: "#f5f5f5"
        },
        {
            key: "warm",
            name: "Тёплая",
            bg: "#16120f",
            side: "#110d0b",
            surface: "#241c18",
            fg: "#fff3e7"
        },
        {
            key: "light",
            name: "Светлая",
            bg: "#f2f4f8",
            side: "#e7eaf0",
            surface: "#ffffff",
            fg: "#171923"
        }
    ]
    property var paletteEntry: themes.find(t => t.key === cfg.theme) || themes[0]
    property color accent: cfg.cover_accent && b.artworkColor ? b.artworkColor : cfg.accent
    property color contrast: accent.r * 0.299 + accent.g * 0.587 + accent.b * 0.114 > 0.47 ? "#111111" : "#ffffff"
    property color bg: cfg.custom_bg || paletteEntry.bg
    property color side: cfg.custom_bg || paletteEntry.side
    property color surface: cfg.custom_surface || paletteEntry.surface
    property color fg: cfg.custom_fg || paletteEntry.fg
    property color muted: tint(fg, 0.69)
    property color line: tint(fg, 0.12)
    property bool backdropActive: false
    property real alpha: (b.wallpaperSource || backdropActive ? 0.79 : 1) - cfg.ui_transparency / 215
    property int settingsPage: 0
    property var groups: [["theme", "accent", "custom_bg", "custom_surface", "custom_fg", "cover_accent", "caption_color", "mica"], ["wallpaper_path", "wallpaper_fit", "wallpaper_opacity", "dim_strength", "ui_transparency", "blur", "brightness", "saturation", "decorations", "glow"], ["cards", "card_size", "compact_rows", "show_plays", "ui_scale", "radius", "reduce_motion", "scroll_speed", "smooth_scroll", "history_days"], ["discord"]]
    property string colorTarget: "accent"
    property bool movingWallpaper: visibility !== Window.Minimized && visible && !cfg.reduce_motion
    property string wall: b.wallpaperSource
    property string suffix: wall.split(".").pop().toLowerCase()
    property bool movie: ["mp4", "webm"].includes(suffix)
    property bool animation: ["apng", "gif", "webp"].includes(suffix)
    property bool apngFallback: suffix === "apng" && animated.status === Image.Ready && animated.frameCount <= 1
    property real zoom: Math.min(cfg.ui_scale / 100, width / 990, height / 635)
    onSettingsPageChanged: prefsScroll.contentY = 0
    property var activeList: b.playlists[pl] || ({})
    property var likeMap: {
        let map = {};
        for (let t of b.likes)
            map[t.id] = true;
        return map;
    }
    property int trendMode: 0
    property int recentLimit: 40
    property int previousPage: 0
    property var similarSeed: ({})
    property bool showSameFolder: false
    property var tasteDraft: []
    property string originalTitle
    property real previousScroll
    property var rows: page === 8 ? (showSameFolder ? b.sameFolder : b.similar) : page === 0 ? (section === 0 ? b.wave : section === 1 ? (trendMode === 2 ? b.relatedTrends : b.trends) : b.recent.slice(0, recentLimit)) : page === 1 ? b.results : page === 2 ? b.likes : page === 3 ? (activeList.tracks || []) : page === 4 ? b.local : page === 7 ? b.queue : []

    property var chosen: ({})
    property int editRow: -1
    property string editMode: ""
    property bool hasSong: song.id !== undefined
    readonly property bool showPause: b.waitingForWave || (b.loading ? b.wantPlay : b.playing)
    readonly property bool popupOpen: editor.visible || picker.visible || actions.visible || releasePopup.visible
    readonly property bool playbackShortcuts: !popupOpen && !(win.activeFocusItem instanceof TextInput)
    color: backdropActive ? win.tint(bg, 0.65) : bg
    function tint(c, a) {
        return Qt.rgba(c.r, c.g, c.b, a);
    }
    function fmt(ms) {
        let s = Math.max(0, Math.floor((ms || 0) / 1000));
        return Math.floor(s / 60) + ":" + (s % 60 < 10 ? "0" : "") + s % 60;
    }
    function count(n) {
        return n >= 1000000 ? (n / 1000000).toFixed(1) + "M" : n >= 1000 ? (n / 1000).toFixed(1) + "K" : String(n || 0);
    }
    function openSimilar(t) {
        if (page !== 8) {
            previousPage = page;
            previousScroll = list.contentY;
        }
        originalTitle = t.title || "Без названия";
        similarSeed = Object.assign({}, t);
        showSameFolder = false;
        b.findSimilar(similarSeed, false);
        page = 8;
        list.positionViewAtBeginning();
    }
    function go(p, i = -1) {
        win.contentItem.forceActiveFocus();
        pl = i;
        page = p;
        if (p === 1) {
            searchBox.forceActiveFocus();
            searchBox.selectAll();
        }
        list.positionViewAtBeginning();
        if (p === 7 && b.index >= 0)
            Qt.callLater(() => list.positionViewAtIndex(b.index, GridView.Contain));
    }
    function edit(op, i = -1) {
        editMode = op;
        editRow = i;
        nameField.text = i < 0 ? "" : b.playlists[i].name;
        editor.open();
        if (op !== "delete") {
            nameField.forceActiveFocus();
            nameField.selectAll();
        }
    }
    function context(t, where, x, y) {
        // The list can replace or reuse this row while the menu is open.
        const pos = where.mapToItem(win.contentItem, x, y);
        chosen = Object.assign({}, t);
        actions.popup(win.contentItem, pos.x, pos.y);
    }
    function alert(msg) {
        toastLabel.text = msg;
        toast.open();
        hideToast.restart();
    }
    Connections {
        target: win.b
        function onUpdateAvailable() {
            releasePopup.open();
        }
        function onNotice(text) {
            win.alert(text);
        }
    }
    Shortcut {
        sequence: "Ctrl+Right"
        enabled: win.playbackShortcuts
        onActivated: win.b.step(1)
    }
    Shortcut {
        sequence: "Ctrl+Left"
        enabled: win.playbackShortcuts
        onActivated: win.b.step(-1)
    }
    Shortcut {
        sequences: ["Ctrl+F", "Ctrl+L"]
        enabled: !win.popupOpen
        onActivated: win.go(1)
    }
    Shortcut {
        sequence: "Space"
        enabled: win.playbackShortcuts
        autoRepeat: false
        onActivated: win.b.toggle()
    }
    Item {
        id: wallpaperLayer
        anchors.fill: parent
        opacity: win.cfg.wallpaper_opacity / 100
        visible: !!win.wall
        clip: true
        layer.enabled: visible && (win.cfg.blur > 0 || win.cfg.brightness !== 0 || win.cfg.saturation !== 0)
        layer.effect: MultiEffect {
            autoPaddingEnabled: false
            blurEnabled: win.cfg.blur > 0
            blur: win.cfg.blur / 100
            brightness: win.cfg.brightness / 100
            saturation: win.cfg.saturation / 100
        }
        Image {
            anchors.fill: parent
            asynchronous: true
            autoTransform: true
            source: win.movie || win.animation ? "" : win.wall
            fillMode: win.cfg.wallpaper_fit ? Image.PreserveAspectFit : Image.PreserveAspectCrop
            sourceSize.width: 2200
        }
        AnimatedImage {
            id: animated
            objectName: "wallAnimation"
            anchors.fill: parent
            visible: win.animation && !win.apngFallback
            source: win.animation ? win.wall : ""
            asynchronous: true
            cache: false
            paused: !win.movingWallpaper
            fillMode: win.cfg.wallpaper_fit ? Image.PreserveAspectFit : Image.PreserveAspectCrop
        }
        Loader {
            anchors.fill: parent
            active: win.movie || win.apngFallback
            sourceComponent: VideoOutput {
                id: output
                fillMode: win.cfg.wallpaper_fit ? VideoOutput.PreserveAspectFit : VideoOutput.PreserveAspectCrop
                MediaPlayer {
                    id: film
                    objectName: "wallVideo"
                    videoOutput: output
                    audioOutput: null
                    source: win.wall
                    loops: MediaPlayer.Infinite
                    onSourceChanged: if (source.toString() && win.movingWallpaper)
                        play()
                    onMediaStatusChanged: {
                        if (mediaStatus === MediaPlayer.LoadedMedia) {
                            if (duration > 600000) {
                                stop();
                                win.b.setWallpaper("");
                                win.alert("Длительность видеообоев ограничена 10 минутами");
                            } else if (win.movingWallpaper)
                                play();
                        }
                    }
                    onPositionChanged: if (!win.movingWallpaper && position > 0)
                        pause()
                    onErrorOccurred: win.alert("Не удалось воспроизвести обои. Проверьте формат файла.")
                }
                Connections {
                    target: win
                    function onMovingWallpaperChanged() {
                        if (win.movingWallpaper)
                            film.play();
                        else
                            film.pause();
                    }
                }
            }
        }
    }
    Rectangle {
        anchors.fill: parent
        color: "black"
        opacity: win.wall ? win.cfg.dim_strength / 100 : 0
    }
    Image {
        anchors.fill: parent
        cache: true
        source: "image://icon/glow/" + win.accent.toString().slice(1)
        opacity: win.cfg.decorations ? win.cfg.glow / 240 : 0
    }
    component SmoothWheel: WheelHandler {
        id: wheel
        required property Flickable view
        parent: view
        property real step: 68
        property bool horizontal: false
        property real goal
        target: null
        blocking: true
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        property NumberAnimation tween: NumberAnimation {
            target: wheel.view
            property: wheel.horizontal ? "contentX" : "contentY"
            duration: 150
            easing.type: Easing.OutCubic
        }
        property Connections interrupts: Connections {
            target: wheel.view
            function onMovementStarted() {
                wheel.tween.stop();
            }
            function onVisibleChanged() {
                wheel.tween.stop();
            }
            function onContentHeightChanged() {
                if (wheel.view.contentHeight <= wheel.view.height)
                    wheel.tween.stop();
            }
        }
        onWheel: event => {
            const pixels = horizontal ? event.pixelDelta.x || event.pixelDelta.y : event.pixelDelta.y;
            const angle = horizontal ? event.angleDelta.x || event.angleDelta.y : event.angleDelta.y;
            if (!pixels && !angle)
                return;
            event.accepted = true;
            const low = horizontal ? view.originX : view.originY;
            const high = low + Math.max(0, horizontal ? view.contentWidth - view.width : view.contentHeight - view.height);
            const position = horizontal ? view.contentX : view.contentY;
            const delta = pixels || angle / 120 * step * win.cfg.scroll_speed / 100;
            const start = tween.running && !pixels && (goal - position) * delta < 0 ? goal : position;
            goal = Math.max(low, Math.min(high, start - delta));
            view.cancelFlick();
            tween.stop();
            if (!pixels && win.cfg.smooth_scroll && !win.cfg.reduce_motion) {
                tween.from = position;
                tween.to = goal;
                tween.start();
            } else if (horizontal)
                view.contentX = goal;
            else
                view.contentY = goal;
        }
    }
    Binding {
        target: trackRows
        property: "source"
        value: win.rows
    }
    component Txt: Text {
        color: win.fg
        font.family: "Segoe UI"
        font.pixelSize: 14
        textFormat: Text.PlainText
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    component Btn: Button {
        id: btn
        property string glyph: ""
        property bool primary: false
        property bool flatBtn: false
        property bool onState: false
        property bool nav: false
        property bool pill: false
        property color ink: primary ? win.contrast : onState ? win.accent : btn.hovered ? win.fg : win.muted
        property int iconSize: 18
        property string tip: ""
        hoverEnabled: true
        implicitHeight: 36
        implicitWidth: nav ? 135 : text ? caption.implicitWidth + 28 + (glyph ? iconSize + 10 : 0) : 36
        opacity: enabled ? 1 : 0.43
        padding: 0
        focusPolicy: Qt.NoFocus
        Accessible.name: text || tip
        ToolTip.visible: hovered && tip !== ""
        ToolTip.text: tip
        ToolTip.delay: 550
        background: Rectangle {
            radius: btn.pill ? height / 2 : btn.text ? win.cfg.radius : width / 2
            color: btn.primary ? (btn.hovered ? Qt.lighter(win.accent, 1.12) : win.accent)
                 : btn.down ? win.tint(win.fg, 0.14)
                 : btn.onState && (btn.nav || btn.pill) ? win.tint(win.accent, btn.hovered ? 0.22 : 0.15)
                 : btn.hovered ? win.tint(win.fg, 0.095) : btn.flatBtn ? "transparent" : win.tint(win.surface, 0.94)
            border.width: btn.flatBtn || btn.primary || btn.pill ? 0 : 1
            border.color: win.line
            Rectangle {
                visible: btn.nav && btn.onState
                width: 3
                height: 20
                radius: 1.5
                color: win.accent
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        contentItem: Item {
            Image {
                id: pic
                visible: !!btn.glyph
                width: btn.iconSize
                height: width
                anchors.verticalCenter: parent.verticalCenter
                x: btn.text ? 13 : (parent.width - width) / 2
                source: btn.glyph ? "image://icon/" + btn.glyph + "/" + btn.ink.toString().slice(1) : ""
                mipmap: true
            }
            Txt {
                id: caption
                text: btn.text
                x: btn.glyph ? pic.x + pic.width + 10 : 0
                height: parent.height
                width: parent.width - x - (btn.glyph ? 8 : 0)
                color: btn.primary ? win.contrast : btn.onState && !btn.nav ? win.accent : win.fg
                font.pixelSize: btn.nav ? 14 : 13
                font.weight: btn.nav || btn.primary || btn.onState ? Font.DemiBold : Font.Medium
                horizontalAlignment: btn.glyph ? Text.AlignLeft : Text.AlignHCenter
            }
        }
        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }
    component Input: TextField {
        id: field
        color: win.fg
        placeholderTextColor: win.muted
        selectionColor: win.accent
        selectedTextColor: win.bg
        font.pixelSize: 14
        leftPadding: 15
        rightPadding: 14
        implicitHeight: 43
        background: Rectangle {
            color: win.tint(win.surface, 0.88)
            radius: win.cfg.radius
            border.color: field.activeFocus ? win.accent : win.line
        }
    }
    component DeviceChoice: ComboBox {
        id: choice
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        textRole: "name"
        valueRole: "id"
        font.pixelSize: 13
        palette.buttonText: win.fg
        palette.text: win.fg
        palette.windowText: win.fg
        palette.window: win.surface
        palette.base: win.surface
        palette.button: win.surface
        palette.highlight: win.accent
        background: Rectangle {
            implicitHeight: 40
            color: win.tint(win.surface, 0.88)
            radius: win.cfg.radius
            border.color: choice.activeFocus ? win.accent : win.line
        }
    }
    component Cover: Rectangle {
        id: art
        property var track: ({})
        radius: win.cfg.radius
        clip: true
        color: win.tint(win.accent, 0.11)
        Rectangle {
            visible: !coverImage.visible && art.width > 84
            anchors.centerIn: parent
            width: parent.width * 0.76
            height: width
            radius: width / 2
            color: win.tint(win.side, 0.74)
            border.color: win.line
            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 0.78
                height: width
                color: "transparent"
                border.color: win.line
                radius: width / 2
            }
            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 0.48
                height: width
                radius: width / 2
                color: win.accent
            }
        }
        Image {
            visible: !coverImage.visible
            anchors.centerIn: parent
            width: parent.width * (art.width > 84 ? 0.22 : 0.52)
            height: width
            source: "image://icon/wave/" + (art.width > 84 ? win.contrast : win.accent).toString().slice(1)
            mipmap: true
        }
        Image {
            id: coverImage
            visible: status === Image.Ready
            anchors.fill: parent
            asynchronous: true
            sourceSize.width: Math.max(120, art.width * 2)
            fillMode: Image.PreserveAspectCrop
            source: art.track.artwork ? win.b.url(art.track.artwork) : ""
        }
    }
    component Bar: Slider {
        id: s
        implicitHeight: 24
        implicitWidth: 100
        background: Rectangle {
            x: s.leftPadding
            y: (s.height - height) / 2
            width: s.availableWidth
            height: 4
            radius: 2
            color: win.tint(win.fg, 0.27)
            Rectangle {
                width: s.visualPosition * parent.width
                height: 4
                radius: 2
                color: win.accent
            }
        }
        handle: Rectangle {
            x: s.leftPadding + s.visualPosition * (s.availableWidth - width)
            y: (s.height - height) / 2
            width: 12
            height: 12
            radius: 6
            color: win.fg
        }
    }
    component ColorRow: RowLayout {
        id: colors
        required property string label
        required property string key
        required property color current
        Layout.fillWidth: true
        spacing: 10
        Txt {
            text: colors.label
            Layout.fillWidth: true
        }
        Rectangle {
            implicitWidth: 42
            implicitHeight: 28
            color: colors.current
            radius: Math.min(7, win.cfg.radius)
            border.color: win.line
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    win.colorTarget = colors.key;
                    colorPicker.selectedColor = colors.current;
                    colorPicker.open();
                }
            }
        }
        Input {
            id: hex
            Layout.preferredWidth: 112
            maximumLength: 7
            text: colors.current.toString()
            onEditingFinished: {
                const value = text.trim().replace(/^#/, "");
                if (/^[A-Fa-f0-9]{6}$/.test(value))
                    win.b.setting(colors.key, "#" + value);
                else
                    win.alert("Введите шесть цифр HEX, например #8b5cf6");
                text = Qt.binding(() => colors.current.toString());
            }
        }
        Btn {
            text: "Пипетка"
            onClicked: win.b.pickPixel(colors.key)
        }
    }
    component Toggle: RowLayout {
        id: toggle
        required property string key
        required property string label
        Layout.fillWidth: true
        Txt {
            text: toggle.label
            Layout.fillWidth: true
        }
        Btn {
            onState: !!win.cfg[toggle.key]
            text: onState ? "Вкл" : "Выкл"
            Layout.preferredWidth: 74
            onClicked: win.b.setting(toggle.key, !onState)
        }
    }
    component Range: RowLayout {
        id: range
        required property string key
        required property string label
        property int low: 0
        property int high: 100
        property int step: 1
        property string unit: "%"
        Layout.fillWidth: true
        Txt {
            text: range.label
            Layout.preferredWidth: 220
        }
        Bar {
            Layout.fillWidth: true
            from: range.low
            to: range.high
            stepSize: range.step
            value: win.cfg[range.key]
            onMoved: win.b.setting(range.key, Math.round(value))
        }
        Txt {
            text: win.cfg[range.key] + range.unit
            Layout.preferredWidth: 65
            horizontalAlignment: Text.AlignRight
        }
    }
    Item {
        id: scaled
        transformOrigin: Item.TopLeft
        scale: win.zoom
        width: win.width / scale
        height: win.height / scale
        Rectangle {
            id: sidebar
            width: 222
            anchors.top: parent.top
            anchors.bottom: player.top
            color: win.tint(win.side, Math.min(1, win.alpha + 0.12))
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: 5
                RowLayout {
                    Layout.preferredHeight: 66
                    Layout.leftMargin: 6
                    spacing: 9
                    Image {
                        source: win.fg.hslLightness < 0.5 ? "image://icon/brand/" + win.fg.toString().slice(1) : "qrc:/assets/brand.png"
                        Layout.preferredWidth: 44
                        Layout.preferredHeight: 44
                        mipmap: true
                    }
                    Column {
                        Txt {
                            text: "SoundBorn"
                            font.pixelSize: 19
                            font.bold: true
                        }
                        Txt {
                            text: "D E S K T O P"
                            font.pixelSize: 10
                            color: win.muted
                        }
                    }
                }
                Repeater {
                    model: 6
                    delegate: Btn {
                        required property int index
                        Layout.fillWidth: true
                        Layout.preferredHeight: 42
                        glyph: win.icons[index]
                        text: win.labels[index]
                        nav: true
                        flatBtn: true
                        onState: win.page === index && (index !== 3 || win.pl === -1)
                        onClicked: win.go(index)
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: win.line
                    Layout.topMargin: 10
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 12
                    Txt {
                        text: "ВАШИ ПЛЕЙЛИСТЫ"
                        font.pixelSize: 11
                        font.letterSpacing: 1
                        color: win.muted
                        Layout.fillWidth: true
                    }
                    Btn {
                        glyph: "plus"
                        flatBtn: true
                        tip: "Создать плейлист"
                        onClicked: win.edit("new")
                    }
                }
                ListView {
                    id: sideLists
                    SmoothWheel {
                        view: sideLists
                        step: 40
                    }
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    clip: true
                    model: win.b.playlists
                    spacing: 4
                    delegate: Btn {
                        required property int index
                        required property var modelData
                        width: ListView.view.width
                        glyph: "playlist"
                        text: modelData.name
                        nav: true
                        flatBtn: true
                        onState: win.page === 3 && win.pl === index
                        onClicked: win.go(3, index)
                    }
                    Txt {
                        visible: !win.b.playlists.length
                        text: "Пока нет плейлистов"
                        x: 12
                        font.pixelSize: 12
                        color: win.muted
                    }
                }
                Btn {
                    nav: true
                    flatBtn: true
                    glyph: "settings"
                    text: "Настройки"
                    onState: win.page === 6
                    Layout.fillWidth: true
                    onClicked: win.go(6)
                }
                Txt {
                    text: "S O U N D B O R N    /    " + Qt.application.version
                    font.pixelSize: 10
                    Layout.leftMargin: 12
                    color: win.muted
                }
            }
        }
        ColumnLayout {
            anchors.left: sidebar.right
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: player.top
            anchors.leftMargin: 30
            anchors.rightMargin: 26
            anchors.topMargin: 23
            anchors.bottomMargin: 12
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                spacing: 9
                Btn {
                    visible: win.page === 8
                    text: "Назад"
                    onClicked: {
                        win.page = win.previousPage;
                        Qt.callLater(() => {
                            list.contentY = win.previousScroll;
                            list.returnToBounds();
                        });
                    }
                }
                Btn {
                    visible: win.page === 3 && win.pl >= 0
                    glyph: "arrow_left"
                    flatBtn: true
                    onClicked: win.go(3)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Txt {
                        text: win.page === 8 ? "Похожие на «" + win.originalTitle + "»" : win.page === 3 && win.pl >= 0 ? (win.activeList.name || "") : win.labels[win.page]
                        font.pixelSize: 30
                        font.weight: Font.Bold
                        Layout.fillWidth: true
                    }
                    Txt {
                        Layout.fillWidth: true
                        color: win.muted
                        font.pixelSize: 13
                        text: win.page === 8 ? win.b.similarInfo : win.page === 0 && win.section === 1 && win.trendMode === 2 ? "По мотивам ваших прослушиваний" : [win.section === 0 ? (win.b.reason || "Персональные рекомендации и тренды SoundCloud") : win.section === 1 && win.trendMode === 1 && !win.b.genres.length ? "Выберите жанр, чтобы начать" : win.section === 1 ? (win.b.trendInfo || "Сейчас в тренде на SoundCloud") : "Недавние прослушивания", win.b.searchInfo || "Найдите трек или исполнителя", win.b.likes.length + " в избранном", win.pl >= 0 ? win.rows.length + " треков" : "Ваши подборки", win.b.importing ? "Читаем файлы…" : "Перетащите файлы или папку в окно", "Определите трек по звуку", "Оформление и поведение приложения", win.b.queue.length + " треков"][win.page]
                    }
                }
                Btn {
                    visible: win.page === 8
                    text: "Обновить"
                    onClicked: win.b.findSimilar(win.similarSeed, true)
                }
                Btn {
                    visible: win.page === 0 && win.section === 0 && win.b.wave.length > 0
                    primary: true
                    glyph: "play"
                    text: "Слушать подборку"
                    onClicked: win.b.playWave(0)
                }
                Btn {
                    visible: win.page === 0 && (win.section === 0 || (win.section === 1 && win.trendMode === 2 && win.b.wavePending))
                    enabled: win.b.waveState !== "loading"
                    text: win.b.waveState === "loading" ? "Загрузка…" : win.b.waveState === "error" ? "Повторить" : win.b.wavePending ? "Применить изменения" : "Обновить подборку"
                    onClicked: win.b.waveState === "error" ? win.b.retryWave() : win.b.recommend(true)
                }
                Btn {
                    visible: win.page === 3 && win.pl === -1
                    text: "Импорт по ссылке"
                    onClicked: playlistImport.open()
                }
                Btn {
                    visible: win.page === 3 && win.pl === -1
                    primary: true
                    glyph: "plus"
                    text: "Новый плейлист"
                    onClicked: win.edit("new")
                }
                Btn {
                    visible: win.page === 3 && win.pl >= 0
                    text: "Переименовать"
                    onClicked: win.edit("rename", win.pl)
                }
                Btn {
                    visible: win.page === 3 && win.pl >= 0
                    glyph: "trash"
                    tip: "Удалить плейлист"
                    onClicked: win.edit("delete", win.pl)
                }
                Btn {
                    visible: win.page === 4
                    enabled: !win.b.importing
                    glyph: "folder"
                    text: "Папка"
                    onClicked: folder.open()
                }
                Btn {
                    visible: win.page === 4
                    enabled: !win.b.importing
                    primary: true
                    text: "Добавить файлы"
                    onClicked: files.open()
                }
                Btn {
                    visible: win.page === 6
                    text: "Сбросить вкладку"
                    onClicked: win.b.resetGroup(win.groups[win.settingsPage])
                }
                Btn {
                    visible: [2, 3, 4].includes(win.page) && win.rows.some(t => !t.unsupported)
                    glyph: "play"
                    primary: true
                    text: "Слушать"
                    onClicked: win.b.play(win.rows, win.rows.findIndex(t => !t.unsupported))
                }
            }
            RowLayout {
                visible: win.page === 0
                spacing: 8
                Repeater {
                    model: ["Для вас", "Тренды", "Вы слушали"]
                    delegate: Btn {
                        required property int index
                        required property string modelData
                        text: modelData
                        pill: true
                        primary: index === win.section
                        onClicked: {
                            win.section = index;
                            list.positionViewAtBeginning();
                        }
                    }
                }
            }
            RowLayout {
                visible: win.page === 8 && win.b.sameFolder.length > 0
                Btn {
                    text: "Похожие"
                    primary: !win.showSameFolder
                    onClicked: {
                        win.showSameFolder = false;
                        list.positionViewAtBeginning();
                    }
                }
                Btn {
                    text: "Из той же папки"
                    primary: win.showSameFolder
                    onClicked: {
                        win.showSameFolder = true;
                        list.positionViewAtBeginning();
                    }
                }
            }
            Flow {
                Layout.fillWidth: true
                visible: win.page === 0 && win.section === 0 && win.b.needsTaste
                spacing: 8
                Repeater {
                    model: [["Хип-хоп", "hip hop"], ["Рок", "rock"], ["Электроника", "electronic"], ["Поп", "pop"], ["Джаз", "jazz"], ["Классика", "classical"]]
                    delegate: Btn {
                        required property var modelData
                        text: modelData[0]
                        primary: win.tasteDraft.includes(modelData[1])
                        onClicked: {
                            let selected = win.tasteDraft.slice();
                            const i = selected.indexOf(modelData[1]);
                            if (i >= 0)
                                selected.splice(i, 1);
                            else if (selected.length < 3)
                                selected.push(modelData[1]);
                            win.tasteDraft = selected;
                        }
                    }
                }
                Btn {
                    text: "Подобрать по жанрам"
                    enabled: win.tasteDraft.length > 0 && win.b.waveState !== "loading"
                    primary: true
                    onClicked: win.b.setting("taste_genres", win.tasteDraft)
                }
            }
            Txt {
                visible: win.page === 7 && win.b.playNext.length > 0
                text: visible ? "Далее вручную · " + win.b.playNext.map(t => t.title || "Без названия").join("  →  ") : ""
                color: win.muted
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            RowLayout {
                visible: win.page === 0 && win.section === 1
                Repeater {
                    model: ["Популярное сейчас", "Жанры для вас", "Похожие на то, что вы слушаете"]
                    delegate: Btn {
                        required property int index
                        required property string modelData
                        text: modelData
                        flatBtn: true
                        pill: true
                        onState: win.trendMode === index
                        onClicked: {
                            win.trendMode = index;
                            win.genre = 0;
                            if (index !== 2)
                                win.b.charts(index === 1 && win.b.genres.length ? "style:" + win.b.genres[0] : "all-music");
                            list.positionViewAtBeginning();
                        }
                    }
                }
            }
            ListView {
                id: genreList
                SmoothWheel {
                    view: genreList
                    horizontal: true
                    step: 120
                }
                visible: win.page === 0 && win.section === 1 && win.trendMode !== 2
                readonly property bool personal: win.trendMode === 1 && win.b.genres.length > 0
                onModelChanged: if (win.page === 0 && win.section === 1 && personal) {
                    win.genre = 0;
                    win.b.charts("style:" + win.b.genres[0]);
                }
                Layout.fillWidth: true
                Layout.preferredHeight: 36
                orientation: ListView.Horizontal
                clip: true
                spacing: 6
                model: personal ? win.b.genres : [win.trendMode === 1 ? "Все жанры" : "Всё", "Электроника", "Хип-хоп", "Рок", "Поп", "R&B", "Инди", "Джаз", "Классика"]
                delegate: Btn {
                    required property int index
                    required property string modelData
                    text: modelData
                    pill: true
                    onState: index === win.genre
                    onClicked: {
                        win.genre = index;
                        win.b.charts(genreList.personal ? "style:" + modelData : ["all-music", "electronic", "hip hop rap", "rock", "pop", "r&b soul", "indie", "jazz", "classical"][index]);
                    }
                }
            }
            Input {
                id: searchBox
                objectName: "trackSearch"
                leftPadding: 46
                rightPadding: 48
                implicitHeight: 48
                Image {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 15
                    width: 21
                    height: width
                    source: "image://icon/search/" + (searchBox.activeFocus ? win.accent : win.fg).toString().slice(1)
                    opacity: searchBox.activeFocus ? 1 : 0.64
                    mipmap: true
                }
                Btn {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    visible: searchBox.text.length > 0
                    flatBtn: true
                    glyph: "close"
                    tip: "Очистить поиск"
                    onClicked: {
                        debounce.stop();
                        searchBox.clear();
                        win.b.search("");
                        searchBox.forceActiveFocus();
                    }
                }
                visible: win.page === 1
                Layout.fillWidth: true
                placeholderText: "Что будем слушать? Трек, артист, жанр…"
                onTextEdited: {
                    debounce.stop();
                    list.resetScroll();
                    win.b.invalidateSearch();
                    if (text.trim().length < 2)
                        win.b.search(text);
                    else
                        debounce.restart();
                }
                onAccepted: {
                    debounce.stop();
                    win.b.search(text);
                }
                Timer {
                    id: debounce
                    interval: 210
                    onTriggered: win.b.search(searchBox.text)
                }
            }
            GridView {
                id: list
                readonly property bool cards: !!win.cfg.cards && [0, 1, 2, 4, 8].includes(win.page)
                cellWidth: cards ? width / Math.max(1, Math.floor(width / (win.cfg.card_size + 14))) : width
                cellHeight: cards ? Math.floor(cellWidth) + 78 : win.cfg.compact_rows ? 52 : 68
                onCardsChanged: Qt.callLater(() => list.positionViewAtBeginning())
                visible: win.page !== 5 && win.page !== 6 && !(win.page === 3 && win.pl < 0)
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                reuseItems: true
                cacheBuffer: Math.ceil(height * 2)
                model: trackRows
                objectName: "tracks"
                readonly property bool inWave: win.page === 0 && win.section === 0
                Binding {
                    target: win.b
                    property: "scrollingWave"
                    value: list.inWave && (list.moving || trackWheel.tween.running || scrollPause.running)
                }
                Binding {
                    target: win.b
                    property: "browsingWave"
                    value: list.inWave && (win.b.scrollingWave || list.contentY > list.originY + 1)
                }
                Timer { id: scrollPause; interval: 1000 }
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                SmoothWheel {
                    id: trackWheel
                    view: list
                    step: list.cellHeight
                }
                Timer {
                    id: prepare
                    property var track
                    interval: 180
                    onTriggered: if (list.visible && !list.moving && track)
                        win.b.prepare(track)
                }
                readonly property string feed: win.page === 1 ? "search" : win.page === 8 && !win.showSameFolder ? "similar" :
                    win.page === 0 && win.section === 1 ? (win.trendMode === 2 ? "related" : "trends") : ""
                readonly property bool inHistory: win.page === 0 && win.section === 2
                readonly property string phase: inWave ? win.b.waveState : inHistory ?
                    (win.recentLimit < win.b.recent.length ? "ready" : "end") : (win.b.pageStates[feed] || "")
                function resetScroll() {
                    trackWheel.tween.stop();
                    list.cancelFlick();
                    prepare.stop();
                    list.positionViewAtBeginning();
                }
                function more() {
                    if (inHistory)
                        win.recentLimit += 40;
                    else if (inWave) {
                        if (phase === "error")
                            win.b.retryWave();
                        else
                            win.b.appendWave();
                    } else if (feed)
                        win.b.loadMore(feed);
                }
                Timer {
                    id: nearEnd
                    interval: 35
                    onTriggered: {
                        if (list.visible && list.count > 0 && list.phase === "ready" && list.height > 0 &&
                            list.contentY - list.originY + list.height + list.cellHeight >= list.contentHeight - 1)
                            list.more();
                    }
                }
                onCountChanged: nearEnd.restart()
                onHeightChanged: nearEnd.restart()
                onPhaseChanged: nearEnd.restart()
                footer: Item {
                    width: list.width - 14
                    height: list.count > 0 && list.phase ? 52 : 0
                    visible: height > 0
                    Btn {
                        anchors.centerIn: parent
                        visible: list.phase === "error" || list.phase === "more"
                        text: list.phase === "error" ? "Повторить" : "Искать дальше"
                        onClicked: list.more()
                    }
                    Txt {
                        anchors.centerIn: parent
                        visible: list.phase === "loading" || list.phase === "end"
                        text: list.phase === "loading" ? "Загружаем ещё…" : "Все треки загружены"
                        color: win.muted
                        font.pixelSize: 13
                    }
                }
                onContentYChanged: {
                    prepare.stop();
                    if (inWave)
                        scrollPause.restart();
                    if (!nearEnd.running)
                        nearEnd.start();
                }
                Connections {
                    target: win
                    function onPageChanged() { list.resetScroll(); }
                    function onSectionChanged() { list.resetScroll(); }
                    function onGenreChanged() { list.resetScroll(); }
                    function onTrendModeChanged() { list.resetScroll(); }
                }
                delegate: Rectangle {
                    id: row
                    required property var trackData
                    required property int index
                    readonly property var t: trackData
                    readonly property bool active: win.page === 7 ? win.b.index === index : win.song.id === t.id
                    readonly property bool over: hover.hovered
                    readonly property bool tile: list.cards
                    readonly property bool blocked: !!t.unsupported
                    readonly property string badge: blocked ? (t.provider || "В SoundCloud") : t.policy === "SNIP" ? "Превью" : ""
                    width: list.cellWidth - 14
                    height: list.cellHeight - (tile ? 14 : 3)
                    radius: win.cfg.radius
                    color: active ? Qt.tint(win.surface, win.tint(win.accent, 0.15)) : over ? Qt.tint(win.surface, win.tint(win.fg, 0.06)) : tile ? win.surface : "transparent"
                    border.width: active ? 1 : 0
                    border.color: win.tint(win.accent, 0.42)
                    function play() {
                        player.forceActiveFocus(Qt.MouseFocusReason);
                        if (blocked)
                            win.b.openOriginal(t);
                        else if (active)
                            win.b.toggle();
                        else if (win.page === 7)
                            win.b.jump(index);
                        else if (win.page === 0 && win.section === 0)
                            win.b.playWave(index);
                        else if (list.inHistory)
                            win.b.play(win.b.recent, index);
                        else if (list.feed && list.phase)
                            win.b.playPage(list.feed, index);
                        else
                            win.b.play(win.rows, index);
                    }
                    HoverHandler {
                        id: hover
                        cursorShape: Qt.PointingHandCursor
                        onHoveredChanged: {
                            if (hovered && !row.active && !row.blocked && !row.t.path) {
                                prepare.track = row.t;
                                prepare.restart();
                            } else if (prepare.track && prepare.track.id === row.t.id)
                                prepare.stop();
                        }
                    }
                    MouseArea {
                        id: clickZone
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: mouse => {
                            if (mouse.button === Qt.RightButton)
                                win.context(row.t, clickZone, mouse.x, mouse.y);
                            else
                                row.play();
                        }
                    }
                    Cover {
                        id: thumb
                        x: row.tile ? Math.round((row.width - width) / 2) : 9
                        y: row.tile ? 10 : 6
                        width: Math.max(1, row.tile ? row.width - 20 : row.height - 12)
                        height: width
                        track: row.t
                    }
                    Txt {
                        id: songName
                        x: row.tile ? 10 : thumb.x + thumb.width + 12
                        y: row.tile ? thumb.y + thumb.height + 10 : row.height / 2 - 19
                        width: Math.max(0, row.width - x - (row.tile ? 10 : 278))
                        text: row.t.title || "Без названия"
                        color: row.active ? win.accent : win.fg
                        font.weight: Font.DemiBold
                    }
                    Txt {
                        x: songName.x
                        y: songName.y + 21
                        width: songName.width
                        text: row.t.artist || "Неизвестный артист"
                        font.pixelSize: 12
                        color: win.muted
                    }
                    Txt {
                        x: row.width - 270
                        y: (row.height - height) / 2
                        width: 116
                        horizontalAlignment: Text.AlignRight
                        visible: !row.tile
                        text: row.badge || (win.cfg.show_plays && row.t.plays ? "▷  " + win.count(row.t.plays) : "")
                        color: row.badge ? win.accent : win.muted
                        font.pixelSize: 12
                    }
                    Txt {
                        x: row.tile ? 10 : row.width - 97 - width
                        y: row.tile ? row.height - 28 - height / 2 : (row.height - height) / 2
                        text: row.tile && row.badge ? row.badge : win.fmt(row.t.duration)
                        width: row.tile ? Math.max(0, row.width - 92) : implicitWidth
                        color: win.muted
                        font.pixelSize: 13
                    }
                    Loader {
                        anchors.fill: parent
                        active: row.over
                        sourceComponent: Item {
                            Btn {
                                x: thumb.x + (thumb.width - width) / 2
                                y: thumb.y + (thumb.height - height) / 2
                                primary: true
                                glyph: row.blocked ? "cloud" : row.active && win.showPause ? "pause" : "play"
                                tip: row.blocked ? "Открыть источник" : ""
                                onClicked: row.play()
                            }
                            Row {
                                x: row.width - width - 7
                                y: row.tile ? row.height - 28 - height / 2 : (row.height - height) / 2
                                Btn {
                                    flatBtn: true
                                    glyph: onState ? "liked" : "heart"
                                    onState: !!win.likeMap[row.t.id]
                                    tip: "Избранное"
                                    onClicked: win.b.like(row.t)
                                }
                                Btn {
                                    flatBtn: true
                                    glyph: "dots"
                                    tip: "Действия с треком"
                                    onClicked: win.context(row.t, this, 0, height)
                                }
                            }
                        }
                    }
                }
                Column {
                    visible: win.rows.length === 0
                    anchors.centerIn: parent
                    spacing: 14
                    Image {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 46
                        height: 46
                        mipmap: true
                        cache: true
                        source: "image://icon/" + win.icons[win.page] + "/939393"
                    }
                    Txt {
                        anchors.horizontalCenter: parent.horizontalCenter
                        font.pixelSize: 20
                        font.weight: Font.DemiBold
                        text: {
                            if (list.phase === "loading")
                                return "Загружаем треки…";
                            if (list.phase === "error")
                                return "Не удалось загрузить треки";
                            if (win.page === 8 || list.feed === "related")
                                return "Похожих треков пока нет";
                            if (win.page === 0)
                                return ["Начните с любимой музыки", "По этому жанру пока нет треков", "Вы ещё ничего не слушали"][win.section];
                            if (win.page === 1)
                                return searchBox.text.trim().length < 2 ? "Найдите свой трек" : "Ничего не найдено";
                            return win.page === 4 ? "Добавьте любимую музыку" : "Здесь пока пусто";
                        }
                    }
                    Txt {
                        anchors.horizontalCenter: parent.horizontalCenter
                        color: win.muted
                        text: {
                            if (win.page === 8)
                                return "";
                            if (win.page === 0)
                                return ["Выберите любимые жанры или найдите артистов и поставьте лайки", "Выберите жанр или перейдите к поиску", "Здесь появятся треки, которые вы слушали"][win.section];
                            if (win.page === 1)
                                return searchBox.text.trim().length < 2 ? "Начните вводить название или имя артиста" : "";
                            if (win.page === 2)
                                return "Нажмите на сердечко рядом с треком";
                            if (win.page === 4)
                                return "Выберите файлы или папку с музыкой";
                            return "Добавьте треки через меню «⋯»";
                        }
                    }
                    Btn {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: list.phase === "error" || list.phase === "more" || (win.page !== 1 && win.page !== 4 && list.phase !== "loading")
                        primary: true
                        text: list.phase === "error" ? "Повторить" : list.phase === "more" ? "Искать дальше" : win.page === 0 && win.section === 0 ? "Открыть тренды" : "Перейти к поиску"
                        onClicked: if (list.phase === "error" || list.phase === "more")
                            list.more()
                        else if (win.page === 0 && win.section === 0)
                            win.section = 1
                        else
                            win.go(1)
                    }
                }
            }
            ListView {
                id: allLists
                SmoothWheel {
                    view: allLists
                    step: 90
                }
                visible: win.page === 3 && win.pl < 0
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                spacing: 8
                model: win.b.playlists
                delegate: Rectangle {
                    id: collection
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 82
                    radius: win.cfg.radius
                    color: win.tint(win.surface, Math.max(0.65, win.alpha))
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.go(3, collection.index)
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 14
                        Cover {
                            track: collection.modelData.tracks[0] || ({
                                    id: collection.index + 3
                                })
                            Layout.preferredWidth: 56
                            Layout.preferredHeight: 56
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Txt {
                                text: collection.modelData.name
                                font.pixelSize: 16
                                font.bold: true
                                Layout.fillWidth: true
                            }
                            Txt {
                                text: "Треков: " + collection.modelData.tracks.length
                                color: win.muted
                            }
                        }
                        Btn {
                            flatBtn: true
                            glyph: "play"
                            tip: "Слушать плейлист"
                            enabled: collection.modelData.tracks.length > 0
                            onClicked: win.b.play(collection.modelData.tracks, 0)
                        }
                        Btn {
                            text: "Переименовать"
                            onClicked: win.edit("rename", collection.index)
                        }
                        Btn {
                            flatBtn: true
                            glyph: "trash"
                            tip: "Удалить плейлист"
                            onClicked: win.edit("delete", collection.index)
                        }
                    }
                }
                Txt {
                    visible: !win.b.playlists.length
                    anchors.centerIn: parent
                    text: "Создайте первый плейлист"
                    color: win.muted
                }
            }
            Flickable {
                id: recognitionScroll
                SmoothWheel {
                    view: recognitionScroll
                }
                visible: win.page === 5
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentHeight: recognition.height + 30
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                Rectangle {
                    id: recognition
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 12
                    width: Math.min(620, parent.width - 24)
                    height: recCol.implicitHeight + 48
                    radius: win.cfg.radius
                    color: win.tint(win.surface, Math.max(0.65, win.alpha))
                    border.color: win.line
                    ColumnLayout {
                        id: recCol
                        readonly property int seconds: fragmentTime.text.length ? Number(fragmentTime.text) : -1
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 24
                        spacing: 10
                        Btn {
                            primary: true
                            glyph: win.b.busy ? "stop" : "mic"
                            iconSize: 32
                            Layout.preferredWidth: 64
                            Layout.preferredHeight: 64
                            enabled: win.b.busy || micChoice.currentIndex >= 0
                            Layout.alignment: Qt.AlignHCenter
                            tip: win.b.busy ? "Отменить" : "Записать микрофон"
                            onClicked: if (win.b.busy)
                                win.b.cancel()
                            else
                                win.b.recognize("mic", micChoice.currentValue)
                        }
                        Txt {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: 21
                            font.bold: true
                            text: win.b.status
                            wrapMode: Text.Wrap
                        }
                        Txt {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: 13
                            color: win.muted
                            wrapMode: Text.Wrap
                            text: win.b.captureDevice || (win.b.busy ? "Нажмите квадрат для отмены" : "Анализируем 10 секунд звука. Отпечаток отправляется в Shazam.")
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 6
                            radius: 3
                            visible: !!win.b.captureDevice
                            color: win.line
                            Rectangle {
                                width: parent.width * win.b.signalLevel
                                height: parent.height
                                radius: 3
                                color: win.accent
                            }
                        }
                        GridLayout {
                            columns: 2
                            Layout.fillWidth: true
                            enabled: !win.b.busy
                            Txt { text: "Микрофон" }
                            DeviceChoice {
                                id: micChoice
                                model: win.b.microphones
                                displayText: currentText || "Нет микрофона"
                            }
                            Txt { text: "Выход Windows" }
                            DeviceChoice {
                                id: outputChoice
                                model: win.b.outputs
                                displayText: currentText || "Нет устройства вывода"
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            enabled: !win.b.busy
                            Input {
                                id: link
                                placeholderText: "Ссылка на видео или аудио"
                                Layout.fillWidth: true
                                onAccepted: if (recCol.seconds <= 86400) win.b.recognize("url", text, recCol.seconds)
                            }
                            Btn {
                                text: "Найти по ссылке"
                                enabled: !fragmentTime.text.length || fragmentTime.acceptableInput
                                primary: true
                                onClicked: win.b.recognize("url", link.text, recCol.seconds)
                            }
                        }
                        RowLayout {
                            Layout.alignment: Qt.AlignHCenter
                            enabled: !win.b.busy
                            spacing: 8
                            Btn {
                                text: "Играющий трек"
                                enabled: !fragmentTime.text.length || fragmentTime.acceptableInput
                                onClicked: win.b.recognize("current", "", recCol.seconds)
                            }
                            Btn {
                                text: "Системный звук"
                                tip: "Записать звук устройства вывода Windows"
                                enabled: outputChoice.currentIndex >= 0
                                onClicked: win.b.recognize("desktop", outputChoice.currentValue)
                            }
                            Btn {
                                text: "Из файла…"
                                enabled: !fragmentTime.text.length || fragmentTime.acceptableInput
                                onClicked: audioFile.open()
                            }
                        }
                        RowLayout {
                            enabled: !win.b.busy
                            Layout.alignment: Qt.AlignHCenter
                            Txt {
                                text: "Начать с отметки, с"
                            }
                            Input {
                                id: fragmentTime
                                Layout.preferredWidth: 85
                                placeholderText: "Авто"
                                validator: IntValidator {
                                    bottom: 0
                                    top: 86400
                                }
                            }
                            Btn {
                                text: "Другой фрагмент"
                                visible: win.b.canRetry
                                enabled: fragmentTime.acceptableInput
                                onClicked: win.b.retryFragment(Number(fragmentTime.text))
                            }
                            Txt {
                                visible: win.b.canRetry
                                Layout.maximumWidth: 175
                                text: win.b.retrySource
                                color: win.muted
                            }
                        }
                        RowLayout {
                            visible: !!win.b.match.title
                            Layout.fillWidth: true
                            spacing: 12
                            Cover {
                                track: win.b.match
                                Layout.preferredWidth: 72
                                Layout.preferredHeight: 72
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Txt {
                                    text: win.b.match.title || ""
                                    font.bold: true
                                    font.pixelSize: 18
                                    Layout.fillWidth: true
                                }
                                Txt {
                                    text: win.b.match.artist || ""
                                    Layout.fillWidth: true
                                }
                                Txt {
                                    text: [win.b.match.album, win.b.match.genre, win.b.match.released].filter(Boolean).join(" · ")
                                    color: win.muted
                                    Layout.fillWidth: true
                                }
                            }
                        }
                        RowLayout {
                            visible: !!win.b.match.title
                            Layout.alignment: Qt.AlignHCenter
                            Btn {
                                text: "Найти в SoundCloud"
                                onClicked: {
                                    win.go(1);
                                    searchBox.text = win.b.match.title + " " + win.b.match.artist;
                                    win.b.search(searchBox.text);
                                }
                            }
                            Btn {
                                text: "Скопировать"
                                onClicked: win.b.copy(win.b.match.artist + " — " + win.b.match.title)
                            }
                        }
                        Txt {
                            visible: win.b.found.length > 0
                            text: "Варианты в SoundCloud"
                            font.bold: true
                            Layout.fillWidth: true
                        }
                        Repeater {
                            model: win.b.found
                            delegate: RowLayout {
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                Btn {
                                    glyph: modelData.unsupported ? "cloud" : "play"
                                    tip: modelData.unsupported ? "Открыть оригинал в SoundCloud" : "Слушать в SoundCloud"
                                    onClicked: win.b.play(win.b.found, index)
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Txt {
                                        Layout.fillWidth: true
                                        text: modelData.artist + " — " + modelData.title
                                    }
                                    Txt {
                                        color: win.muted
                                        font.pixelSize: 12
                                        text: (modelData.exact ? "Совпадают артист и название" : "Другой вариант") + (modelData.unsupported ? " · Формат не поддерживается" : modelData.policy === "SNIP" ? " · Превью" : "")
                                    }
                                }
                            }
                        }
                    }
                }
            }
            RowLayout {
                visible: win.page === 6
                spacing: 8
                Repeater {
                    model: ["Тема", "Обои", "Интерфейс", "Сервисы"]
                    delegate: Btn {
                        required property int index
                        required property string modelData
                        text: modelData
                        primary: win.settingsPage === index
                        onClicked: win.settingsPage = index
                    }
                }
            }
            Flickable {
                id: prefsScroll
                SmoothWheel {
                    view: prefsScroll
                }
                visible: win.page === 6
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentHeight: prefs.implicitHeight + 25
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                ColumnLayout {
                    id: prefs
                    width: Math.min(760, parent.width - 18)
                    spacing: 14
                    Panel {
                        visible: win.settingsPage === 0
                        heading: "Тема"
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 9
                            Repeater {
                                model: win.themes
                                delegate: Rectangle {
                                    id: tile
                                    required property var modelData
                                    Layout.fillWidth: true
                                    implicitHeight: 65
                                    radius: win.cfg.radius
                                    color: tile.modelData.bg
                                    border.color: win.cfg.theme === tile.modelData.key ? win.accent : win.line
                                    border.width: win.cfg.theme === tile.modelData.key ? 2 : 1
                                    Txt {
                                        anchors.centerIn: parent
                                        text: tile.modelData.name
                                        color: tile.modelData.fg
                                        font.bold: true
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: {
                                            win.b.resetGroup(["custom_bg", "custom_surface", "custom_fg"]);
                                            win.b.setting("theme", tile.modelData.key);
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            spacing: 12
                            Repeater {
                                model: ["#ff5500", "#ff2d55", "#8b5cf6", "#3b82f6", "#14b8a6", "#22c55e", "#ec4899", "#eab308"]
                                delegate: Rectangle {
                                    required property string modelData
                                    width: 30
                                    height: 30
                                    radius: win.cfg.radius
                                    color: modelData
                                    border.width: win.cfg.accent === modelData ? 2 : 0
                                    border.color: win.fg
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.b.setting("accent", parent.modelData)
                                    }
                                }
                            }
                        }
                        ColorRow {
                            key: "accent"
                            label: "Акцент"
                            current: win.cfg.accent
                        }
                        Toggle {
                            key: "cover_accent"
                            label: "Брать акцент с обложки трека"
                        }
                        ColorRow {
                            key: "caption_color"
                            label: "Заголовок окна"
                            current: win.cfg.caption_color
                        }
                        RowLayout {
                            Btn {
                                text: "Чёрный заголовок"
                                onClicked: win.b.setting("caption_color", "#000000")
                            }
                            Btn {
                                text: "Цвет акцента"
                                onClicked: win.b.setting("caption_color", win.accent.toString())
                            }
                        }
                        Toggle {
                            key: "mica"
                            label: "Фон окна Mica  ·  Windows 11"
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 0
                        heading: "Редактор темы"
                        ColorRow {
                            key: "custom_bg"
                            label: "Фон"
                            current: win.bg
                        }
                        ColorRow {
                            key: "custom_surface"
                            label: "Панели и карточки"
                            current: win.surface
                        }
                        ColorRow {
                            key: "custom_fg"
                            label: "Текст"
                            current: win.fg
                        }
                        RowLayout {
                            Btn {
                                text: "Сохранить тему"
                                primary: true
                                onClicked: saveTheme.open()
                            }
                            Btn {
                                text: "Импортировать"
                                onClicked: loadTheme.open()
                            }
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 1
                        heading: "Обои"
                        RowLayout {
                            Layout.fillWidth: true
                            Rectangle {
                                implicitWidth: 122
                                implicitHeight: 76
                                color: win.bg
                                clip: true
                                radius: win.cfg.radius
                                ShaderEffectSource {
                                    anchors.fill: parent
                                    sourceItem: win.settingsPage === 1 && win.page === 6 && win.wall ? wallpaperLayer : null
                                    textureSize: Qt.size(244, 152)
                                    live: true
                                }
                                Txt {
                                    anchors.centerIn: parent
                                    text: "Нет обоев"
                                    visible: !win.wall
                                    color: win.muted
                                }
                            }
                            Txt {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                text: win.wall ? win.b.wallpaperName() : "Изображение или видео"
                                elide: Text.ElideMiddle
                            }
                            Btn {
                                text: "Выбрать…"
                                primary: true
                                onClicked: wallpaper.open()
                            }
                            Btn {
                                text: "Убрать"
                                enabled: !!win.cfg.wallpaper_path
                                onClicked: win.b.setWallpaper("")
                            }
                        }
                        Txt {
                            color: win.muted
                            text: "Изображения до 32 МБ и 600 кадров. MP4 и WebM до 250 МБ и 10 минут."
                            font.pixelSize: 12
                        }
                        Toggle {
                            key: "wallpaper_fit"
                            label: "Показывать картинку целиком"
                        }
                        Range {
                            key: "wallpaper_opacity"
                            label: "Видимость обоев"
                        }
                        Range {
                            key: "dim_strength"
                            label: "Затемнение фона"
                        }
                        Range {
                            key: "blur"
                            label: "Размытие"
                        }
                        Range {
                            key: "brightness"
                            label: "Яркость"
                            low: -100
                        }
                        Range {
                            key: "saturation"
                            label: "Насыщенность"
                            low: -100
                        }
                        Range {
                            key: "ui_transparency"
                            label: "Прозрачность интерфейса"
                        }
                        Toggle {
                            key: "decorations"
                            label: "Декоративное свечение"
                        }
                        Range {
                            key: "glow"
                            label: "Интенсивность свечения"
                            visible: win.cfg.decorations
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 2
                        heading: "Список треков"
                        RowLayout {
                            Btn {
                                text: "Вертикальный список"
                                primary: !win.cfg.cards
                                onClicked: win.b.setting("cards", false)
                            }
                            Btn {
                                text: "Карточки"
                                primary: !!win.cfg.cards
                                onClicked: win.b.setting("cards", true)
                            }
                        }
                        Range {
                            key: "card_size"
                            label: "Размер карточек"
                            low: 160
                            high: 280
                            step: 4
                            unit: " px"
                            visible: win.cfg.cards
                        }
                        Toggle {
                            key: "compact_rows"
                            label: "Компактные строки"
                        }
                        Toggle {
                            key: "show_plays"
                            label: "Показывать прослушивания"
                        }
                        Range {
                            key: "scroll_speed"
                            label: "Скорость прокрутки"
                            low: 25
                            high: 300
                            step: 5
                        }
                        Toggle {
                            key: "smooth_scroll"
                            label: "Плавная прокрутка"
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 2
                        heading: "Интерфейс"
                        Range {
                            key: "ui_scale"
                            label: "Масштаб интерфейса"
                            low: 80
                            high: 130
                            step: 5
                        }
                        Txt {
                            visible: win.zoom * 100 + 1 < win.cfg.ui_scale
                            text: "Увеличьте окно для выбранного масштаба"
                            color: win.muted
                        }
                        Range {
                            key: "radius"
                            label: "Скругления"
                            high: 24
                            unit: " px"
                        }
                        Toggle {
                            key: "reduce_motion"
                            label: "Меньше анимаций"
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 2
                        heading: "История для рекомендаций"
                        RowLayout {
                            Repeater {
                                model: [[3, "3 дня"], [7, "Неделя"], [30, "Месяц"]]
                                delegate: Btn {
                                    required property var modelData
                                    text: modelData[1]
                                    primary: win.cfg.history_days === modelData[0]
                                    onClicked: win.b.setting("history_days", modelData[0])
                                }
                            }
                        }
                        Txt {
                            text: "Если за выбранный срок меньше пяти записей, берём 30 дней. Лайки учитываем за всё время."
                            color: win.muted
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 3
                        heading: "Discord"
                        Toggle {
                            key: "discord"
                            label: "Показывать музыку в Discord"
                        }
                        Txt {
                            visible: !!win.b.discordInfo
                            text: win.b.discordInfo
                            color: win.muted
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 3
                        heading: "Обновления"
                        RowLayout {
                            Txt {
                                text: "SoundBorn " + Qt.application.version
                                Layout.fillWidth: true
                            }
                            Btn {
                                text: "Проверить обновления"
                                enabled: !win.b.checking
                                onClicked: win.b.checkUpdates()
                            }
                        }
                        Txt {
                            text: win.b.updateInfo
                            visible: !!text
                            color: win.muted
                        }
                    }
                    Panel {
                        visible: win.settingsPage === 3
                        heading: "SoundBorn"
                        RowLayout {
                            Image {
                                source: win.fg.hslLightness < 0.5 ? "image://icon/brand/" + win.fg.toString().slice(1) : "qrc:/assets/brand.png"
                                Layout.preferredHeight: 68
                                Layout.preferredWidth: 68
                                mipmap: true
                            }
                            ColumnLayout {
                                Layout.leftMargin: 12
                                Txt {
                                    text: "Developers     wardened0"
                                    font.bold: true
                                }
                                Txt {
                                    text: "Testers             uzumi_."
                                    color: win.muted
                                }
                                Txt {
                                    text: "Лицензия MIT"
                                    color: win.muted
                                    font.pixelSize: 12
                                }
                            }
                        }
                    }
                }
            }
        }
        Rectangle {
            id: player
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 106
            color: win.tint(win.side, Math.min(1, win.alpha + 0.17))
            Rectangle {
                width: parent.width
                height: 1
                color: win.line
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 20
                anchors.rightMargin: 17
                spacing: 16
                RowLayout {
                    Layout.minimumWidth: 215
                    Layout.preferredWidth: scaled.width * 0.25
                    Layout.maximumWidth: scaled.width * 0.25
                    spacing: 12
                    Cover {
                        track: win.song
                        Layout.preferredWidth: 60
                        Layout.preferredHeight: 60
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3
                        Txt {
                            text: win.song.title || "Ничего не играет"
                            Layout.fillWidth: true
                            font.bold: true
                        }
                        Txt {
                            text: win.b.waitingForWave ? "Ждём треки…" : win.b.loading ? (win.showPause ? "Загрузка…" : "Пауза · загрузка…") : win.song.artist || "Выберите трек"
                            Layout.fillWidth: true
                            color: win.muted
                            font.pixelSize: 12
                        }
                    }
                    Btn {
                        flatBtn: true
                        glyph: "dots"
                        visible: win.hasSong
                        tip: "Действия с треком"
                        onClicked: win.context(win.song, this, 0, 0)
                    }
                    Btn {
                        flatBtn: true
                        visible: win.hasSong
                        onState: !!win.likeMap[win.song.id]
                        glyph: onState ? "liked" : "heart"
                        onClicked: win.b.like(win.song)
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 10
                        Btn {
                            flatBtn: true
                            glyph: "shuffle"
                            tip: "Перемешать"
                            onState: win.b.shuffle
                            onClicked: win.b.shuffle = !win.b.shuffle
                        }
                        Btn {
                            flatBtn: true
                            glyph: "prev"
                            tip: "Предыдущий"
                            onClicked: win.b.step(-1)
                        }
                        Btn {
                            primary: true
                            glyph: win.showPause ? "pause" : "play"
                            tip: win.showPause ? "Пауза" : "Воспроизвести"
                            iconSize: 22
                            Layout.preferredWidth: 44
                            Layout.preferredHeight: 44
                            onClicked: {
                                player.forceActiveFocus(Qt.MouseFocusReason);
                                win.b.toggle();
                            }
                        }
                        Btn {
                            flatBtn: true
                            glyph: "next"
                            tip: "Следующий"
                            onClicked: win.b.step(1)
                        }
                        Btn {
                            flatBtn: true
                            glyph: win.b.repeat === 2 ? "repeat_one" : "repeat"
                            onState: win.b.repeat > 0
                            tip: ["Без повтора", "Повтор очереди", "Повтор трека"][win.b.repeat]
                            onClicked: win.b.repeat = (win.b.repeat + 1) % 3
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Txt {
                            Layout.preferredWidth: Math.max(32, endTime.implicitWidth)
                            horizontalAlignment: Text.AlignRight
                            text: win.fmt(scrub.draggingTrack ? scrub.fraction * win.b.duration : win.b.position)
                            font.pixelSize: 11
                            color: win.muted
                        }
                        Item {
                            id: waveform
                            Layout.fillWidth: true
                            Layout.preferredHeight: 31
                            property real progress: scrub.draggingTrack ? scrub.fraction : win.b.duration ? Math.min(1, win.b.position / win.b.duration) : 0
                            property var samples: win.b.peaks
                            property real maximum: samples.reduce((a, x) => Math.max(a, x), 1)
                            Row {
                                spacing: 2
                                anchors.verticalCenter: parent.verticalCenter
                                Repeater {
                                    model: Math.max(0, Math.floor(waveform.width / 4))
                                    delegate: Rectangle {
                                        required property int index
                                        width: 2
                                        radius: 1
                                        anchors.verticalCenter: parent.verticalCenter
                                        height: waveform.samples.length ? Math.max(3, 29 * waveform.samples[Math.floor(index * 4 / waveform.width * waveform.samples.length)] / waveform.maximum) : win.hasSong ? 5 + Math.abs(18 * Math.sin(index * 12.69) * Math.cos(index * 0.17)) : 3
                                        color: index * 4 < waveform.width * waveform.progress ? win.accent : "#60aaaaaa"
                                    }
                                }
                            }
                            Rectangle {
                                width: 10
                                height: 10
                                radius: 5
                                visible: scrub.containsMouse || scrub.pressed
                                color: win.accent
                                anchors.verticalCenter: parent.verticalCenter
                                x: waveform.progress * (parent.width - width)
                            }
                            MouseArea {
                                id: scrub
                                objectName: "seekBar"
                                anchors.fill: parent
                                enabled: win.hasSong && win.b.duration > 0
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                property real fraction: Math.max(0, Math.min(1, mouseX / Math.max(1, width)))
                                property var trackId
                                property int trackIndex: -1
                                readonly property bool sameTrack: trackId === win.song.id && trackIndex === win.b.index
                                readonly property bool draggingTrack: pressed && sameTrack
                                onPressed: {
                                    player.forceActiveFocus(Qt.MouseFocusReason);
                                    trackId = win.song.id;
                                    trackIndex = win.b.index;
                                }
                                onReleased: if (sameTrack)
                                    win.b.seek(Math.round(fraction * win.b.duration))
                                ToolTip.visible: containsMouse || pressed
                                ToolTip.text: win.fmt(fraction * win.b.duration)
                            }
                        }
                        Txt {
                            id: endTime
                            text: win.fmt(win.b.duration)
                            font.pixelSize: 11
                            color: win.muted
                        }
                    }
                }
                RowLayout {
                    spacing: 1
                    Btn {
                        glyph: "queue"
                        tip: "Очередь"
                        flatBtn: true
                        onState: win.page === 7
                        onClicked: win.go(7)
                    }
                    Btn {
                        glyph: "mic"
                        flatBtn: true
                        tip: "Распознать играющий трек"
                        onClicked: {
                            win.go(5);
                            if (win.hasSong)
                                win.b.recognize("current", "");
                        }
                    }
                    Btn {
                        property real saved: 0.75
                        glyph: win.b.volume > 0 ? "volume" : "volume_mute"
                        flatBtn: true
                        tip: "Включить / выключить звук"
                        onClicked: if (win.b.volume > 0) {
                            saved = win.b.volume;
                            win.b.loudness(0);
                        } else
                            win.b.loudness(saved)
                    }
                    Bar {
                        value: win.b.volume
                        onMoved: win.b.loudness(value)
                        Layout.preferredWidth: 104
                    }
                }
            }
        }
    }
    component Panel: Rectangle {
        id: panel
        default property alias items: inside.data
        property string heading
        Layout.fillWidth: true
        implicitHeight: inside.implicitHeight + 36
        color: win.tint(win.surface, Math.max(0.58, win.alpha))
        border.color: win.line
        radius: win.cfg.radius
        ColumnLayout {
            id: inside
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 18
            spacing: 12
            Txt {
                text: panel.heading
                font.bold: true
                font.pixelSize: 16
            }
        }
    }
    component Option: MenuItem {
        id: option
        implicitHeight: visible ? 36 : 0
        height: implicitHeight
        contentItem: Txt {
            text: option.text
            font.pixelSize: 13
            leftPadding: 7
        }
        background: Rectangle {
            color: option.highlighted ? win.tint(win.fg, 0.125) : "transparent"
            radius: 6
        }
    }
    Menu {
        id: actions
        width: 258
        padding: 6
        background: Rectangle {
            radius: win.cfg.radius
            color: win.surface
            border.color: win.line
        }
        Option {
            text: "Найти похожие треки"
            onTriggered: win.openSimilar(win.chosen)
        }
        Option {
            text: win.likeMap[win.chosen.id] ? "Убрать из избранного" : "В избранное"
            onTriggered: win.b.like(win.chosen)
        }
        Option {
            text: "Играть следующим"
            enabled: !win.chosen.unsupported
            onTriggered: win.b.enqueue(win.chosen, true)
        }
        Option {
            text: "Не интересно"
            visible: win.page === 0 && (win.section === 0 || (win.section === 1 && win.trendMode === 2))
            onTriggered: win.b.dislike(win.chosen)
        }
        Option {
            text: "Добавить в очередь"
            enabled: !win.chosen.unsupported
            onTriggered: win.b.enqueue(win.chosen, false)
        }
        Option {
            text: "Добавить в плейлист…"
            onTriggered: picker.open()
        }
        Option {
            text: "Убрать из плейлиста"
            visible: win.page === 3 && win.pl >= 0 && win.rows.some(t => t.id === win.chosen.id)
            onTriggered: win.b.playlist("remove", win.pl, "", win.chosen)
        }
        Option {
            text: win.chosen.path ? "Копировать путь" : "Копировать ссылку"
            visible: !!(win.chosen.path || win.chosen.permalink)
            onTriggered: win.b.copy(win.chosen.path || win.chosen.permalink || "")
        }
        Option {
            text: "Показать в папке"
            visible: !!win.chosen.path
            onTriggered: win.b.reveal(win.chosen.path)
        }
        Option {
            text: "Убрать из библиотеки"
            visible: !!win.chosen.path && win.b.local.some(t => t.id === win.chosen.id)
            onTriggered: win.b.removeLocal(win.chosen)
        }
        Option {
            text: "Открыть оригинал"
            visible: !!win.chosen.permalink
            onTriggered: win.b.openOriginal(win.chosen)
        }
    }
    Popup {
        id: picker
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        width: 380
        height: Math.min(430, 144 + win.b.playlists.length * 44)
        padding: 19
        background: Rectangle {
            color: win.surface
            radius: win.cfg.radius
            border.color: win.line
        }
        ColumnLayout {
            anchors.fill: parent
            Txt {
                text: "Добавить в плейлист"
                font.bold: true
                font.pixelSize: 19
            }
            ListView {
                id: chooseLists
                SmoothWheel {
                    view: chooseLists
                    step: 40
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: win.b.playlists
                spacing: 5
                delegate: Btn {
                    required property int index
                    required property var modelData
                    width: ListView.view.width
                    text: modelData.name
                    glyph: "playlist"
                    onClicked: {
                        win.b.playlist("add", index, "", win.chosen);
                        picker.close();
                    }
                }
            }
            Btn {
                text: "Новый плейлист"
                primary: true
                Layout.fillWidth: true
                onClicked: {
                    picker.close();
                    win.edit("addNew");
                }
            }
        }
    }
    Popup {
        id: editor
        anchors.centerIn: Overlay.overlay
        modal: true
        width: 410
        height: 194
        padding: 22
        focus: true
        background: Rectangle {
            color: win.surface
            radius: win.cfg.radius
            border.color: win.line
        }
        function commit() {
            if (win.editMode !== "delete" && !nameField.text.trim())
                return;
            if (win.editMode === "delete")
                win.go(3);
            win.b.playlist(win.editMode === "addNew" ? "new" : win.editMode, win.editRow, nameField.text, win.editMode === "addNew" ? win.chosen : {});
            close();
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 13
            Txt {
                text: win.editMode === "delete" ? "Удалить плейлист?" : win.editMode === "rename" ? "Название плейлиста" : "Новый плейлист"
                font.bold: true
                font.pixelSize: 20
            }
            Input {
                id: nameField
                Layout.fillWidth: true
                placeholderText: "Название"
                visible: win.editMode !== "delete"
                onAccepted: editor.commit()
            }
            Txt {
                text: nameField.text
                visible: win.editMode === "delete"
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Btn {
                    text: "Отмена"
                    onClicked: editor.close()
                }
                Btn {
                    text: win.editMode === "delete" ? "Удалить" : "Сохранить"
                    primary: true
                    enabled: win.editMode === "delete" || nameField.text.trim().length > 0
                    onClicked: editor.commit()
                }
            }
        }
    }
    Popup {
        id: releasePopup
        closePolicy: win.b.downloading ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        anchors.centerIn: Overlay.overlay
        width: Math.min(540, win.width - 48)
        height: Math.min(470, win.height - 60)
        modal: true
        focus: true
        padding: 22
        background: Rectangle {
            radius: 16
            color: win.surface
            border.color: win.line
        }
        ColumnLayout {
            anchors.fill: parent
            spacing: 16
            Txt {
                text: "Доступен SoundBorn " + (win.b.update.version || "")
                font.bold: true
                font.pixelSize: 21
            }
            ScrollView {
                id: changes
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                SmoothWheel {
                    view: changes.contentItem
                }
                Txt {
                    width: parent.width
                    textFormat: Text.PlainText
                    text: win.b.update.notes || "Подробности на странице релиза."
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }
            Txt {
                text: win.b.updateInfo + (win.b.downloading ? "  " + win.b.updateProgress + "%" : "")
                color: win.muted
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: win.b.downloading
                value: win.b.updateProgress / 100
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Btn {
                    text: win.b.downloading ? "Отменить" : "Позже"
                    onClicked: win.b.downloading ? win.b.cancelDownload() : releasePopup.close()
                }
                Btn {
                    primary: true
                    visible: !win.b.downloading
                    text: win.b.update.automatic ? "Обновить и перезапустить" : "Скачать на GitHub"
                    onClicked: {
                        if (win.b.update.automatic)
                            win.b.downloadUpdate();
                        else {
                            Qt.openUrlExternally(win.b.update.url);
                            releasePopup.close();
                        }
                    }
                }
            }
        }
    }
    Popup {
        id: playlistImport
        anchors.centerIn: Overlay.overlay
        width: Math.min(490, win.width - 40)
        height: importForm.implicitHeight + 44
        padding: 22
        modal: true
        focus: true
        closePolicy: win.b.playlistImporting ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onOpened: playlistLink.forceActiveFocus()
        background: Rectangle {
            color: win.surface
            radius: win.cfg.radius
            border.color: win.line
        }
        Connections {
            target: win.b
            function onPlaylistImported(row) {
                playlistLink.clear();
                playlistImport.close();
                win.go(3, row);
            }
        }
        contentItem: ColumnLayout {
            id: importForm
            spacing: 12
            Txt {
                text: "Импорт плейлиста"
                font.bold: true
                font.pixelSize: 20
            }
            Txt {
                text: "Публичная ссылка на SoundCloud, Spotify, Яндекс Музыку, YouTube, YouTube Music или Deezer. Для треков с других площадок плеер ищет совпадение в SoundCloud."
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.muted
            }
            Input {
                id: playlistLink
                Layout.fillWidth: true
                placeholderText: "Вставьте ссылку на плейлист"
                enabled: !win.b.playlistImporting
                onAccepted: if (text.trim()) win.b.importPlaylist(text)
            }
            Txt {
                visible: text.length > 0
                text: win.b.playlistImportError
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Btn {
                    text: "Закрыть"
                    enabled: !win.b.playlistImporting
                    onClicked: playlistImport.close()
                }
                Btn {
                    primary: true
                    text: win.b.playlistImporting ? "Импортируем…" : "Импортировать"
                    enabled: !win.b.playlistImporting && playlistLink.text.trim().length > 0
                    onClicked: win.b.importPlaylist(playlistLink.text)
                }
            }
        }
    }

    Popup {
        id: toast
        x: (win.width - width) / 2
        y: win.height - player.height * win.zoom - height - 18
        padding: 14
        background: Rectangle {
            color: win.surface
            radius: 11
            border.color: win.line
        }
        contentItem: RowLayout {
            Txt {
                id: toastLabel
                Layout.maximumWidth: 650
                wrapMode: Text.Wrap
            }
            Btn {
                visible: win.b.canUndoHide && toastLabel.text === "Скрыто из рекомендаций"
                text: "Отменить"
                primary: true
                onClicked: {
                    win.b.undoHide();
                    toast.close();
                }
            }
        }
        Timer {
            id: hideToast
            interval: 3100
            onTriggered: toast.close()
        }
    }
    FileDialog {
        id: files
        fileMode: FileDialog.OpenFiles
        nameFilters: ["Музыка (*.mp3 *.m4a *.aac *.mp4 *.flac *.wav *.ogg *.oga *.opus *.wma *.aiff *.aif *.ape)"]
        onAccepted: win.b.importFiles(selectedFiles)
    }
    FolderDialog {
        id: folder
        onAccepted: win.b.importFiles([selectedFolder])
    }
    FileDialog {
        id: audioFile
        nameFilters: ["Аудио и видео (*.mp3 *.flac *.wav *.m4a *.ogg *.aac *.opus *.mp4 *.mov *.mkv *.webm)", "Все файлы (*)"]
        onAccepted: win.b.recognize("file", selectedFile.toString(), recCol.seconds)
    }
    ColorDialog {
        id: colorPicker
        title: "Выбор цвета"
        onAccepted: win.b.setting(win.colorTarget, selectedColor.toString())
    }
    FileDialog {
        id: saveTheme
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: ["Тема SoundBorn (*.json)"]
        onAccepted: win.b.preset(selectedFile, true)
    }
    FileDialog {
        id: loadTheme
        nameFilters: ["Тема SoundBorn (*.json)"]
        onAccepted: win.b.preset(selectedFile, false)
    }
    FileDialog {
        id: wallpaper
        nameFilters: ["Обои (*.jpg *.jpeg *.png *.bmp *.webp *.gif *.apng *.mp4 *.webm)"]
        onAccepted: win.b.setWallpaper(selectedFile)
    }
    DropArea {
        anchors.fill: parent
        enabled: !win.popupOpen
        onEntered: drag => {
            if (!drag.hasUrls || !(drag.supportedActions & Qt.CopyAction)) {
                drag.accepted = false;
                return;
            }
            for (const url of drag.urls) {
                if (!url.toString().startsWith("file:")) {
                    drag.accepted = false;
                    return;
                }
            }
            drag.accept(Qt.CopyAction);
        }
        onPositionChanged: drag => drag.accept(Qt.CopyAction)
        onDropped: drop => {
            // The library keeps file paths. Never authorize moving the originals.
            drop.accept(Qt.CopyAction);
            win.go(4);
            win.b.importFiles(drop.urls);
        }
        Rectangle {
            visible: parent.containsDrag
            anchors.fill: parent
            color: win.tint(win.bg, 0.9)
            border.color: win.accent
            border.width: 3
            Txt {
                anchors.centerIn: parent
                text: "Добавить в «Мою музыку»"
                font.pixelSize: 24
            }
        }
    }
}
