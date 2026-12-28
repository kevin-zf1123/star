import XCTest

// Launch the preinstalled simulator app. No signing identity or production cut is needed.
#if targetEnvironment(simulator)
final class RSUITests: XCTestCase {
    private let app = XCUIApplication(bundleIdentifier: "org.retas-rebuild.studio.pad")

    private enum Control: Int {
        case paper = 2
        case compactExit = 28948, lockCanvasOrientation = 28925, discardSettings = 29005, thisSession = 347
        case save = 104, undo = 105, redo = 106, settings = 109, export = 192
        case exportProject = 15967, stillFormat = 84206, cancelStill = 84244, cancelFilters = 42702
        case openColor = 3550, cancelColor = 13028, proof = 13011, preview = 13018
        case workspace = 14503, subview = 21, subDrawings = 20800, subPictures = 20802
        case referenceFiles = 23210, pictureGrid = 23209
        case imageFiles = 32502, photos = 32503, imageFolder = 32504, closeImages = 32505
        case backdrop = 28900, commandSearch = 26880, commandQuery = 26881
        case layerName = 15602, layerProperties = 15711
        case trackOverlays = 20606, trackClose = 25001, trackReset = 25002
        case firstTrackOpacity = 25102, firstTrackFull = 25104, firstTrackMono = 25105
        case firstTrackHalf = 25106, firstTrackTint = 25107, redTint = 25010
        case lightOrb = 14508, alignShortcut = 14506, poseShortcut = 14507
        case foldLocal = 18474, foldShared = 18475
        case alignButton = 18456, poseButton = 20422, alignApply = 15812, cancelPose = 24302, panelCorner = 757
        case registerNeighbors = 20418, showLightStrip = 20423, throughAll = 20424, lightMultiply = 20428
        case lightTint = 20425, lightMono = 15661, lightHalf = 15662
        case cancelTint = 15607, applyTint = 15608, hexColor = 15610, blueChip = 15624
        case trackMode = 14512, lightMode = 14513, oneExposure = 14514, tableThrough = 14515
        case modifierOrb = 14520, modifierCommand = 14521, modifierOption = 14522
        case modifierShift = 14523, modifierSpace = 14524
        case strip = 14510, tableStrip = 14511
        case stripPreferences = 25200, cancelStrip = 25213
        case outputProcess = 25510, inputProcess = 25511, restoreTool = 25512
        case orbOptions = 3551, gestures = 14612, touchPolicy = 14614, doneGestures = 14601
        case textTool = 59, choices = 190
        case toneLabel = 25624, toneSettings = 25625, toneEnabled = 25930
        case toneShape = 25932, gridVisible = 25920, gridReset = 25926
        case circleOptions = 25953, circle = 25967, direction = 25968, typeCancel = 21715
        case collapseMenu = 110, editPointInput = 25981
        case discardPath = 25983, backPoint = 25984, closePath = 25985, finishPath = 25986
        case compactTools = 25808
        case toolDetails = 25807, toolSetup = 26806, chooseSubtool = 25802, routeOutput = 25810, routeInput = 25811
        case resetRoute = 25812, registerTool = 25816, cancelSetup = 907, applySetup = 919
        case layerBlend = 25602, layerReference = 25604, layerDraft = 25605
        case addMask = 25613, editMask = 25616, dropMask = 25620
        case timeline = 14814, playbackOptions = 214
        case timelineMode = 27901, applyWorkspace = 27903
        case customizeBar = 41120, customizeSelection = 41121
        case closeCommandBar = 41126, commandDivider = 41131, commandColor = 41132
        case commandRemove = 41138, restoreCommands = 41139
        case keyboardSettings = 117, shortcutScope = 911
        case paperEye = 23761, paperOpacity = 23762, paperPercent = 23763
        case zoom = 20740, playView = 20742
        case first = 853, last = 854, startPlay = 863, playScope = 21733, hint = 861
        case ring = 14500, next = 14812, xsheet = 14813
        case grid = 15001, paperTab = 15003, project = 15004
        case undoSheet = 15009, redoSheet = 15010, fill = 15011
        case home = 21013, backToWorkspace = 21005
        case browseFiles = 23718, fileRows = 23703, fileField = 23711, saveFileEdit = 23712
        case fileStatus = 23717, fileDrawing = 23715
        case selectTracks = 24824, currentTrack = 24835, clearTracks = 24836
        case acceptTracks = 24846, animationTrackA = 27002
        case display = 3695, linePreview = 3696, glassScope = 343, frost = 338
        case penPage = 3650, openPressure = 3659, openTilt = 3755, autoTablet = 3754
        case devicePicker = 3744, eraserMode = 3756, cancelPressure = 3752
        case movie = 15973, wholeSheet = 23606, sound = 23608, cancelMovie = 23621
        case shadow = 21734, fromPlayhead = 21735, movieShadow = 23623
        case finish = 15974, coreSheet = 23825, animationStyle = 23819
        case outputCorrection = 23842, outputShadow = 23844, cancelFinish = 23870
        case apply = 15307
        case dialogTitle = 15901, confirm = 15904, newCut = 21002
        case editCutTracks = 39701, cutTemplate = 39702, cutImport = 39703, cutDestination = 39704
        case cutNewFolder = 39717, cutNewTrack = 39718, cutNewCamera = 39719, cutParent = 39727
        case cutRows = 39720, cutApply = 39733, cutDismiss = 39731, cutTarget = 39729
    }

    private func item(_ control: Control) -> XCUIElement {
        app.descendants(matching: .any)["spiderui.\(control.rawValue)"].firstMatch
    }

    @discardableResult
    private func ready(_ control: Control, enabled: Bool = true) -> XCUIElement {
        let element = item(control)
        if !element.exists {
            XCTAssertTrue(element.waitForExistence(timeout: 8), "\(control) missing")
        }
        if element.isEnabled != enabled {
            XCTAssertTrue(element.wait(for: \.isEnabled, toEqual: enabled, timeout: 8), "\(control) state")
        }
        return element
    }

    private func revealCommand(_ control: Control) -> XCUIElement {
        let button = item(control)
        let next = app.buttons["Next commands"].firstMatch
        for _ in 0..<6 {
            if button.exists && button.isHittable && button.frame.width >= 24 { break }
            guard next.exists && next.isEnabled else { break }
            next.tap()
        }
        let visible = ready(control)
        XCTAssertTrue(visible.isHittable)
        return visible
    }

    private func menu() {
        ready(.paper).tap(withNumberOfTaps: 1, numberOfTouches: 4)
        ready(.project)
    }

    private func start(_ demo: Bool) {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = demo ? .portrait : .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en"] + (demo ? ["--demo"] : [])
        app.launch()
        XCTAssertTrue(app.wait(for: .runningForeground, timeout: 10))
        if demo { menu() } else { ready(.newCut) }
    }

    func testDeveloperPressureIR() throws {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo"]
        app.launch()
        ready(.compactExit).tap()
        let developer = app.buttons["Developer"].firstMatch
        try XCTSkipUnless(developer.waitForExistence(timeout: 4), "Requires a developer build of STAR")
        developer.tap()
        let pressure = app.buttons["Pen pressure IR"].firstMatch
        XCTAssertTrue(pressure.waitForExistence(timeout: 4))
        pressure.tap()
        let enabled = app.buttons["Pressure IR on"].firstMatch
        XCTAssertTrue(enabled.waitForExistence(timeout: 4))
        let pad = app.descendants(matching: .any)["Test pad · Last 6 s"].firstMatch
        XCTAssertTrue(pad.isHittable)
        pad.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.72))
            .press(forDuration: 0.15, thenDragTo: pad.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.25)))
        enabled.tap()
        XCTAssertTrue(app.buttons["Bypass · Use input pressure"].firstMatch.waitForExistence(timeout: 3))
        app.buttons["Reset"].firstMatch.tap()
        XCTAssertTrue(enabled.waitForExistence(timeout: 3))
        XCTAssertFalse(item(.undo).isEnabled)
    }

    func testPaperPositionThroughLayoutAndRotation() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        // Compare the actual ink in the middle of the screen. The canvas
        // accessibility frame is clipped to the unobstructed input area.
        let side = 96
        func sample(_ name: String) -> [UInt8] {
            ready(.paper)
            let screen = XCUIScreen.main.screenshot()
            let record = XCTAttachment(screenshot: screen)
            record.name = name
            record.lifetime = .keepAlways
            add(record)
            let image = screen.image
            let format = UIGraphicsImageRendererFormat()
            format.scale = 1
            let size = CGSize(width: side, height: side)
            let cropped = UIGraphicsImageRenderer(size: size, format: format).image { _ in
                image.draw(at: CGPoint(x: (size.width - image.size.width) / 2,
                                       y: (size.height - image.size.height) / 2))
            }
            var pixels = [UInt8](repeating: 0, count: side * side)
            pixels.withUnsafeMutableBytes { bytes in
                let context = CGContext(data: bytes.baseAddress, width: side, height: side,
                                        bitsPerComponent: 8, bytesPerRow: side, space: CGColorSpaceCreateDeviceGray(),
                                        bitmapInfo: CGImageAlphaInfo.none.rawValue)!
                context.draw(cropped.cgImage!, in: CGRect(origin: .zero, size: size))
            }
            return pixels
        }
        let reference = sample("Compact")
        XCTAssertGreaterThan(reference.filter { $0 < 100 }.count, 50)
        func compare(_ name: String, rotated: Bool = false) {
            let result = sample(name)
            var delta = 0
            for i in reference.indices {
                let p = rotated ? (i % side) * side + side - 1 - i / side : i
                delta += abs(Int(reference[i]) - Int(result[p]))
            }
            XCTAssertLessThan(Double(delta) / Double(reference.count), 4, name)
        }
        ready(.compactExit).tap()
        XCTAssertTrue(item(.compactExit).waitForNonExistence(timeout: 5))
        compare("Normal with side panels")
        revealCommand(.settings).tap()
        ready(.display).tap()
        ready(.lockCanvasOrientation).tap()
        ready(.thisSession).tap()
        XCTAssertTrue(item(.thisSession).waitForNonExistence(timeout: 4))
        XCUIDevice.shared.orientation = .portrait
        XCTAssertTrue(app.wait(for: .runningForeground, timeout: 4))
        compare("Portrait with orientation lock", rotated: true)
        XCUIDevice.shared.orientation = .landscapeLeft
        compare("Back to landscape")
    }

    func testReturnOrbAndCanvasOrientation() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        let orb = ready(.compactExit)
        XCTAssertTrue(orb.isHittable)
        orb.tap()
        XCTAssertTrue(orb.waitForNonExistence(timeout: 5))
        ready(.paper)
        revealCommand(.settings).tap()
        ready(.display).tap()
        let lock = ready(.lockCanvasOrientation)
        XCTAssertFalse(lock.isSelected)
        lock.tap()
        XCTAssertTrue(lock.wait(for: \.isSelected, toEqual: true, timeout: 5))
        XCUIDevice.shared.orientation = .portrait
        XCTAssertTrue(ready(.lockCanvasOrientation).isSelected)
        ready(.lockCanvasOrientation).tap()
        XCTAssertTrue(item(.lockCanvasOrientation).wait(for: \.isSelected, toEqual: false, timeout: 5))
    }

    func testCompactSizeLockAfterBackgrounding() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        ready(.paper)
        func toggle(_ name: String) -> XCUIElement {
            let result = app.descendants(matching: .any)
                .matching(NSPredicate(format: "label == %@", name)).firstMatch
            XCTAssertTrue(result.waitForExistence(timeout: 5))
            XCTAssertTrue(result.isHittable)
            return result
        }
        toggle("Lock tool size").tap()
        XCTAssertTrue(toggle("Unlock tool size").isSelected)
        XCUIDevice.shared.press(.home)
        XCTAssertTrue(app.wait(for: .runningBackground, timeout: 5) || app.state == .runningBackgroundSuspended)
        app.activate()
        XCTAssertTrue(app.wait(for: .runningForeground, timeout: 10))
        let locked = toggle("Unlock tool size")
        XCTAssertTrue(locked.isSelected)
        locked.tap()
        XCTAssertFalse(toggle("Lock tool size").isSelected)
        ready(.lightOrb).tap()
        let local = ready(.foldLocal)
        let original = local.label
        local.tap()
        XCTAssertNotEqual(ready(.foldLocal).label, original)
    }

    func testCompactModifierOrb() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        let canvas = ready(.paper)
        let orb = ready(.modifierOrb)
        let keys: [Control] = [.modifierCommand, .modifierOption, .modifierShift, .modifierSpace]
        for key in keys {
            let target = ready(key)
            XCTAssertTrue(target.isHittable)
            XCTAssertGreaterThanOrEqual(target.frame.width, 43)
            target.press(forDuration: 0.52)
            XCTAssertTrue(target.wait(for: \.isSelected, toEqual: false, timeout: 2))
            XCTAssertFalse(orb.isSelected)
        }
        // The grip moves the entire pad. The fingers never start a long
        // press menu, a playback command or a persistent modifier.
        let start = orb.frame.midX
        let to = canvas.coordinate(withNormalizedOffset: CGVector(dx: 0.32, dy: 0.48))
        orb.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
            .press(forDuration: 0.08, thenDragTo: to)
        XCTAssertGreaterThan(orb.frame.midX, start + 80)
        for key in keys { XCTAssertTrue(ready(key).isHittable) }
        let snapshot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        snapshot.name = "Four momentary modifier keys"
        snapshot.lifetime = .keepAlways
        add(snapshot)
        orb.tap()
        ready(.cancelSetup).tap()
        ready(.modifierOrb)
    }

    func testCompactFlipperAndColorPick() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        let canvas = ready(.paper)
        let pick = app.descendants(matching: .any)
            .matching(NSPredicate(format: "label == %@", "Auto-select line color")).firstMatch
        XCTAssertTrue(pick.waitForExistence(timeout: 6))
        pick.tap()
        XCTAssertTrue(pick.wait(for: \.isSelected, toEqual: true, timeout: 4))
        let from = canvas.coordinate(withNormalizedOffset: CGVector(dx: 0.44, dy: 0.36))
        let to = canvas.coordinate(withNormalizedOffset: CGVector(dx: 0.58, dy: 0.62))
        from.press(forDuration: 0.05, thenDragTo: to)
        XCTAssertTrue(pick.wait(for: \.isSelected, toEqual: false, timeout: 4))
        let orb = app.descendants(matching: .any)
            .matching(NSPredicate(format: "label BEGINSWITH %@", "Timeline · Drag")).firstMatch
        XCTAssertTrue(orb.waitForExistence(timeout: 4))
        let middle = canvas.coordinate(withNormalizedOffset: CGVector(dx: 0.48, dy: 0.27))
        orb.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
            .press(forDuration: 0.08, thenDragTo: middle)
        let strip = ready(.strip)
        XCTAssertTrue(strip.isHittable)
        let snapshot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        snapshot.name = "Floating single track and permanent tool choices"
        snapshot.lifetime = .keepAlways
        add(snapshot)
        let grip = CGVector(dx: 0.2, dy: 16 / strip.frame.height)
        strip.coordinate(withNormalizedOffset: grip).tap()
        ready(.cancelStrip).tap()
        XCTAssertTrue(item(.cancelStrip).waitForNonExistence(timeout: 4))
    }

    func testDragFlipperBetweenOrbs() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        let time = app.descendants(matching: .any)
            .matching(NSPredicate(format: "label BEGINSWITH %@", "Timeline · Drag")).firstMatch
        let canvas = ready(.paper)
        XCTAssertTrue(time.waitForExistence(timeout: 6))
        let lamp = ready(.lightOrb)
        let middle = canvas.coordinate(withNormalizedOffset: CGVector(dx: 0.46, dy: 0.32))
        let origin = CGVector(dx: 0.5, dy: 0.5)
        time.coordinate(withNormalizedOffset: origin).press(forDuration: 0.08, thenDragTo: middle)
        func grip(_ control: Control) -> XCUICoordinate {
            let box = ready(control)
            return box.coordinate(withNormalizedOffset: CGVector(dx: 19 / box.frame.width, dy: 16 / box.frame.height))
        }
        grip(.strip).press(forDuration: 0.08, thenDragTo: lamp.coordinate(withNormalizedOffset: origin))
        XCTAssertTrue(ready(.tableStrip).isHittable)
        XCTAssertTrue(ready(.lightMode).isSelected)
        grip(.tableStrip).press(forDuration: 0.08, thenDragTo: middle)
        XCTAssertTrue(ready(.lightMode).isSelected)
        XCTAssertTrue(time.isHittable)
        grip(.tableStrip).press(forDuration: 0.08, thenDragTo: time.coordinate(withNormalizedOffset: origin))
        XCTAssertTrue(ready(.trackMode).isSelected)
        XCTAssertTrue(ready(.strip).isHittable)
        func toggleReturn(_ mode: Control) {
            let selected = ready(mode)
            XCTAssertTrue(selected.isSelected)
            let original = selected.label
            selected.tap()
            XCTAssertTrue(selected.wait(for: \.label, toEqual: original + " · Keep on release", timeout: 3))
            XCTAssertTrue(selected.isSelected)
            let cue = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
            cue.name = original + " with spring return off"
            cue.lifetime = .keepAlways
            add(cue)
            selected.tap()
            XCTAssertTrue(selected.wait(for: \.label, toEqual: original, timeout: 3))
            XCTAssertTrue(selected.isSelected)
        }
        toggleReturn(.trackMode)
        let a = ready(.trackMode).coordinate(withNormalizedOffset: origin)
        let b = ready(.lightMode).coordinate(withNormalizedOffset: origin)
        a.press(forDuration: 0.12, thenDragTo: b)
        XCTAssertTrue(ready(.lightMode).isSelected)
        toggleReturn(.lightMode)
        ready(.trackMode).tap()
        let row = ready(.strip)
        row.coordinate(withNormalizedOffset: CGVector(dx: 1 - 19 / row.frame.width, dy: 18 / row.frame.height)).tap()
        XCTAssertTrue(row.waitForNonExistence(timeout: 3))
        XCTAssertTrue(item(.tableStrip).waitForNonExistence(timeout: 3))
        XCTAssertTrue(time.isHittable)
    }

    func testLightTableColorControls() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "zh-Hans", "--demo", "--settings", ""]
        app.launch()
        ready(.lightOrb).tap()
        ready(.registerNeighbors).tap()
        ready(.lightTint).tap()
        ready(.lightHalf).tap()
        ready(.blueChip).tap()
        XCTAssertTrue(ready(.lightHalf).isSelected)
        ready(.applyTint).tap()
        XCTAssertTrue(item(.applyTint).waitForNonExistence(timeout: 3))
        ready(.lightTint).tap()
        XCTAssertTrue(ready(.lightHalf).isSelected)
        let displayed = ready(.hexColor).value as? String
        XCTAssertEqual(displayed?.uppercased(), "#0000FF")
        ready(.lightMono).tap()
        ready(.cancelTint).tap()
        ready(.lightTint).tap()
        XCTAssertTrue(ready(.lightHalf).isSelected)
        ready(.cancelTint).tap()
    }

    func testReferenceFlipperAndShowAll() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "zh-Hans", "--demo", "--settings", ""]
        app.launch()
        let orb = ready(.lightOrb)
        orb.tap()
        ready(.registerNeighbors).tap()
        let initial = ready(.throughAll).isSelected
        ready(.throughAll).tap()
        XCTAssertTrue(item(.throughAll).wait(for: \.isSelected, toEqual: !initial, timeout: 3))
        let table = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        table.name = "Reference controls"
        table.lifetime = .keepAlways
        add(table)
        ready(.showLightStrip).tap()
        let strip = ready(.tableStrip)
        XCTAssertTrue(item(.showLightStrip).waitForNonExistence(timeout: 3))
        XCTAssertTrue(strip.isHittable)
        let vertical = strip.frame.height > strip.frame.width
        let original = strip.frame
        func tapAt(_ right: CGFloat, _ top: CGFloat) {
            strip.coordinate(withNormalizedOffset: CGVector(dx: 1 - right / strip.frame.width,
                                                             dy: top / strip.frame.height)).tap()
        }
        tapAt(57, 18)
        XCTAssertTrue(strip.wait(for: \.exists, toEqual: true, timeout: 3))
        XCTAssertEqual(strip.frame.height > strip.frame.width, !vertical)
        XCTAssertEqual(strip.frame.midX, original.midX, accuracy: 1.5)
        XCTAssertEqual(strip.frame.midY, original.midY, accuracy: 1.5)
        let view = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        view.name = "Attached vertical flipper"
        view.lifetime = .keepAlways
        add(view)
        tapAt(19, 18)
        XCTAssertTrue(strip.waitForNonExistence(timeout: 4))
        ready(.lightOrb).tap()
        XCTAssertEqual(ready(.throughAll).isSelected, !initial)
        XCTAssertTrue(ready(.alignButton).isHittable)
        ready(.showLightStrip).tap()
        XCTAssertTrue(ready(.tableStrip).isHittable)
        XCTAssertEqual(strip.frame.height > strip.frame.width, !vertical)
    }

    func testEditRegisteredToolWithoutKeyboard() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "zh-Hans", "--demo", "--settings", ""]
        app.launch()
        menu()
        ready(.compactTools).tap()
        let input = ready(.routeInput)
        XCTAssertTrue(ready(.chooseSubtool).isHittable)
        XCTAssertTrue(ready(.routeOutput).isHittable)
        ready(.resetRoute, enabled: false)
        func advance() {
            input.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
                .press(forDuration: 0.06, thenDragTo: input.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: -0.7)))
            ready(.resetRoute)
        }
        advance()
        let panel = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        panel.name = "Edit existing subtool on iPad"
        panel.lifetime = .keepAlways
        add(panel)
        ready(.registerTool).tap()
        ready(.resetRoute, enabled: false)
        ready(.cancelSetup).tap()
        ready(.discardSettings).tap()
        XCTAssertTrue(item(.routeInput).waitForNonExistence(timeout: 4))
        ready(.workspace).tap()
        XCTAssertFalse(item(.restoreTool).exists)
        ready(.toolDetails).tap()
        ready(.toolSetup).tap()
        advance()
        ready(.applySetup).tap()
        ready(.restoreTool).tap()
        XCTAssertTrue(item(.restoreTool).waitForNonExistence(timeout: 4))
    }

    func testPlaceCurveWithoutKeyboard() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "zh-Hans", "--demo", "--settings", ""]
        app.launch()
        menu()
        func advance(_ control: Control) {
            let widget = ready(control)
            widget.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).press(forDuration: 0.07,
                thenDragTo: widget.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: -0.7)))
        }
        // Only this ephemeral simulator session accepts a finger as the drawing pen.
        ready(.settings).tap()
        ready(.orbOptions).tap()
        ready(.gestures).tap()
        advance(.touchPolicy)
        ready(.doneGestures).tap()
        if !item(.workspace).exists { menu() }
        ready(.compactTools).tap()
        advance(.routeInput) // straight
        advance(.routeInput) // quadratic
        advance(.routeInput) // cubic
        XCTAssertTrue(ready(.editPointInput).isSelected)
        ready(.applySetup).tap()
        if item(.workspace).exists { ready(.collapseMenu).tap() }
        let paper = ready(.paper)
        func anchor(_ x: CGFloat, _ y: CGFloat) {
            paper.coordinate(withNormalizedOffset: CGVector(dx: x, dy: y)).tap()
        }
        anchor(0.31, 0.47)
        ready(.finishPath, enabled: false)
        anchor(0.68, 0.47)
        ready(.finishPath)
        ready(.backPoint).tap()
        ready(.finishPath, enabled: false)
        anchor(0.68, 0.47)
        anchor(0.35, 0.25)
        XCTAssertTrue(ready(.discardPath).isHittable)
        let panel = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        panel.name = "Cubic controls on iPad"
        panel.lifetime = .keepAlways
        add(panel)
        anchor(0.64, 0.69)
        XCTAssertTrue(item(.finishPath).waitForNonExistence(timeout: 4))
        if !item(.undo).exists { menu() }
        ready(.undo).tap()
        ready(.redo)
    }

    func testToneAndGridOnDrawing() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "zh-Hans", "--demo", "--settings", ""]
        app.launch()
        menu()
        ready(.workspace).tap()
        ready(.toneLabel).tap()
        let toggle = ready(.toneSettings)
        XCTAssertTrue(toggle.isHittable)
        toggle.tap()
        XCTAssertTrue(ready(.toneEnabled).isSelected)
        XCTAssertTrue(ready(.toneShape).isHittable)
        let capture = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        capture.name = "Move tone without moving the layer"
        capture.lifetime = .keepAlways
        add(capture)
        ready(.toneEnabled).tap()
        XCTAssertFalse(ready(.toneLabel).isSelected)
        // The grid is the preceding preset in the move group.
        let field = ready(.choices)
        let a = field.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
        let b = field.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 1.7))
        a.press(forDuration: 0.07, thenDragTo: b)
        XCTAssertTrue(ready(.gridVisible).isSelected)
        ready(.gridReset, enabled: false)
        ready(.gridVisible).tap()
        XCTAssertTrue(item(.gridVisible).wait(for: \.isSelected, toEqual: false, timeout: 4))
    }

    func testChangeTextGestureOnTablet() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "zh-Hans", "--demo", "--settings", ""]
        app.launch()
        menu()
        // XCTest produces a finger contact. Enable it only in this isolated
        // simulator profile. The normal drawing policy requires a stylus.
        ready(.settings).tap()
        ready(.orbOptions).tap()
        ready(.gestures).tap()
        let input = ready(.touchPolicy)
        input.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).press(forDuration: 0.07,
            thenDragTo: input.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: -0.7)))
        ready(.doneGestures).tap()
        if !item(.workspace).exists { menu() }
        ready(.workspace).tap()
        let tool = ready(.textTool)
        XCTAssertTrue(tool.isHittable)
        tool.tap()
        let choose = ready(.choices)
        choose.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).press(forDuration: 0.07,
            thenDragTo: choose.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: -0.7)))
        ready(.circleOptions)
        let paper = ready(.paper)
        paper.coordinate(withNormalizedOffset: CGVector(dx: 0.55, dy: 0.5)).tap()
        XCTAssertTrue(ready(.circle).isSelected)
        let inside = ready(.direction)
        inside.tap()
        XCTAssertTrue(inside.wait(for: \.isSelected, toEqual: true, timeout: 4))
        let shot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        shot.name = "Circular text settings on iPad"
        shot.lifetime = .keepAlways
        add(shot)
        ready(.typeCancel).tap()
        XCTAssertTrue(item(.circle).waitForNonExistence(timeout: 4))
    }

    func testExistingToolRoutingAndLayers() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        menu()
        ready(.workspace).tap()
        ready(.toolDetails).tap()
        let input = ready(.inputProcess)
        XCTAssertTrue(ready(.outputProcess).isHittable)
        input.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
            .press(forDuration: 0.05, thenDragTo: input.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: -0.7)))
        ready(.restoreTool).tap()
        XCTAssertTrue(item(.restoreTool).waitForNonExistence(timeout: 3))
        let reference = ready(.layerReference)
        reference.tap()
        XCTAssertTrue(reference.wait(for: \.isSelected, toEqual: true, timeout: 4))
        ready(.addMask).tap()
        XCTAssertTrue(ready(.editMask).isSelected)
        ready(.dropMask).tap()
        XCTAssertTrue(item(.editMask).waitForNonExistence(timeout: 3))
        ready(.layerBlend).tap()
        let picker = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        picker.name = "Input, output and layer blend list"
        picker.lifetime = .keepAlways
        add(picker)
    }

    func testSubviewGestureAndPhotoSources() throws {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo"]
        app.launch()
        menu()
        ready(.workspace).tap()
        ready(.subDrawings).tap()
        let drawing = ready(.subview)
        drawing.pinch(withScale: 1.8, velocity: 1.5)
        let detail = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        detail.name = "Drawing subview after pinch"
        detail.lifetime = .keepAlways
        add(detail)
        ready(.subPictures).tap()
        if !item(.referenceFiles).exists { ready(.pictureGrid).tap() }
        ready(.referenceFiles).tap()
        XCTAssertTrue(ready(.photos).isHittable)
        XCTAssertTrue(ready(.imageFiles).isHittable)
        XCTAssertTrue(ready(.imageFolder).isHittable)
        let sources = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        sources.name = "Files and Photos in subview"
        sources.lifetime = .keepAlways
        add(sources)
        ready(.photos).tap()
        let cancel = app.buttons.matching(NSPredicate(format:
            "NOT (identifier BEGINSWITH 'spiderui.') AND label IN %@",
            ["Cancel", "Close", "取消", "关闭", "キャンセル", "閉じる"])).firstMatch
        XCTAssertTrue(cancel.waitForExistence(timeout: 10), app.debugDescription)
        XCTAssertTrue(cancel.wait(for: \.isHittable, toEqual: true, timeout: 5))
        cancel.tap()
        XCTAssertTrue(cancel.waitForNonExistence(timeout: 5))
        XCTAssertTrue(ready(.photos).wait(for: \.isHittable, toEqual: true, timeout: 5))
        ready(.closeImages).tap()
        ready(.referenceFiles)
    }

    func testBackgroundTakesOneImage() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .portrait
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo"]
        app.launch()
        menu()
        ready(.settings).tap()
        ready(.display).tap()
        ready(.backdrop).tap()
        XCTAssertTrue(ready(.photos).isHittable)
        XCTAssertTrue(ready(.imageFiles).isHittable)
        XCTAssertFalse(item(.imageFolder).exists)
        ready(.closeImages).tap()
        XCTAssertTrue(ready(.backdrop).isHittable)
    }

    func testDrawingClipboardAndUndo() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo"]
        app.launch()
        ready(.compactExit).tap()
        ready(.paper)

        func edit(_ title: String) {
            app.buttons["Edit"].firstMatch.tap()
            let row = app.buttons[title].firstMatch
            XCTAssertTrue(row.waitForExistence(timeout: 4))
            row.tap()
        }
        ready(.undo, enabled: false)
        edit("Select all")
        ready(.undo)
        edit("Copy")
        ready(.undo).tap()
        ready(.undo, enabled: false)
        for cel in ["A5.dga", "A4.dga"] {
            app.buttons[cel].firstMatch.tap()
            ready(.undo, enabled: false)
            edit("Paste as new layer or plane")
            ready(.undo).tap()
            ready(.undo, enabled: false)
            ready(.redo).tap()
            ready(.undo).tap()
            ready(.undo, enabled: false)
        }
    }

    func testHoldAndScrollCommandBar() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo"]
        app.launch()
        ready(.compactExit).tap()
        let save = ready(.save)
        let target = ready(.paper).coordinate(withNormalizedOffset: CGVector(dx: 0.58, dy: 0.62))
        save.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
            .press(forDuration: 0.74, thenDragTo: target)
        XCTAssertTrue(item(.save).waitForNonExistence(timeout: 4))
        ready(.customizeBar).tap()
        ready(.restoreCommands).tap()
        for _ in 0..<8 {
            ready(.commandColor).tap()
        }
        ready(.closeCommandBar).tap()

        let next = app.buttons["Next commands"].firstMatch
        XCTAssertTrue(next.waitForExistence(timeout: 4))
        let previous = app.buttons["Previous commands"].firstMatch
        XCTAssertFalse(previous.isEnabled)
        let start = ready(.customizeBar).coordinate(withNormalizedOffset: CGVector(dx: -3, dy: 0.5))
        start.press(forDuration: 0.06, thenDragTo: start.withOffset(CGVector(dx: -104, dy: 0)))
        XCTAssertTrue(previous.wait(for: \.isEnabled, toEqual: true, timeout: 4))
        ready(.customizeBar).tap()
        ready(.restoreCommands).tap()
        ready(.closeCommandBar).tap()
        XCTAssertTrue(ready(.save).isHittable)
    }

    func testCommandAndSelectionBars() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo"]
        app.launch()
        ready(.compactExit).tap()
        ready(.customizeBar).tap()
        ready(.commandDivider).tap()
        ready(.commandColor).tap()
        ready(.commandRemove).tap()
        ready(.restoreCommands).tap()
        ready(.closeCommandBar).tap()
        let edit = app.buttons["Edit"].firstMatch
        edit.tap()
        let selectAll = app.buttons["Select all"].firstMatch
        XCTAssertTrue(selectAll.waitForExistence(timeout: 4))
        selectAll.tap()
        ready(.customizeSelection).tap()
        ready(.commandColor).tap()
        ready(.commandRemove)
        let record = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        record.name = "Selection command palette"
        record.lifetime = .keepAlways
        add(record)
        ready(.restoreCommands).tap()
        ready(.closeCommandBar).tap()
        ready(.customizeSelection)
        ready(.undo).tap()
        XCTAssertTrue(item(.customizeSelection).waitForNonExistence(timeout: 4))
    }

    func testCompactShortcutScope() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo"]
        app.launch()
        ready(.lightOrb).tap()
        ready(.lightMultiply)
        ready(.compactExit).tap()
        let menu = app.buttons["File"].firstMatch
        XCTAssertTrue(menu.waitForExistence(timeout: 4))
        XCTAssertTrue(menu.isHittable)
        revealCommand(.keyboardSettings).tap()
        for name in ["Pop-up panels", "Tools", "Main menu"] {
            let scope = ready(.shortcutScope)
            XCTAssertTrue(scope.isHittable)
            scope.tap()
            let option = app.buttons.matching(NSPredicate(format: "label == %@", name)).firstMatch
            XCTAssertTrue(option.waitForExistence(timeout: 3))
            option.tap()
            XCTAssertEqual(ready(.shortcutScope).value as? String, name)
        }
    }

    func testHardwareKeysInEditors() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .portrait
        for rename in [false, true] {
            app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo"]
            app.launch()
            ready(.compactExit).tap()
            if rename {
                ready(.layerProperties).tap()
                ready(.layerName).tap()
            } else {
                revealCommand(.keyboardSettings).tap()
                ready(.commandSearch).tap()
            }
            let edit = ready(rename ? .layerName : .commandQuery)
            XCTAssertTrue(app.textFields.firstMatch.waitForExistence(timeout: 3))
            edit.typeKey("a", modifierFlags: .command)
            for letter in ["b", "p", "z", "e", "r", "3"] {
                edit.typeKey(letter, modifierFlags: [])
            }
            XCTAssertEqual(edit.value as? String, "bpzer3")
            edit.typeKey(.leftArrow, modifierFlags: [])
            edit.typeKey("x", modifierFlags: [])
            XCTAssertEqual(edit.value as? String, "bpzerx3")
            app.terminate()
        }
    }

    func testVisiblePlaybackCanBeReleased() throws {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        menu()
        ready(.timeline).tap()
        let slider = ready(.zoom)
        slider.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()
        let level = Double(ready(.zoom).value as? String ?? "") ?? -1
        XCTAssertTrue((0.3...0.7).contains(level))
        ready(.playView).tap()
        XCTAssertTrue(ready(.playView).wait(for: \.isSelected, toEqual: true, timeout: 3))
        ready(.playbackOptions).tap()
        XCTAssertTrue(ready(.playScope).isSelected)
        XCTAssertTrue(ready(.shadow).isSelected)
        XCTAssertTrue(ready(.fromPlayhead).isSelected)
        ready(.shadow).tap()
        XCTAssertFalse(ready(.shadow).isSelected)
        ready(.shadow).tap()
        let first = try XCTUnwrap(Int(ready(.first).value as? String ?? ""))
        let last = try XCTUnwrap(Int(ready(.last).value as? String ?? ""))
        XCTAssertEqual(last - first + 1, Int(pow(7.0, 1.0 - level).rounded()))
        XCTAssertTrue(ready(.hint).label.contains("\(first) – \(last)"))
        ready(.playScope).tap()
        XCTAssertFalse(ready(.playScope).isSelected)
        XCTAssertEqual(ready(.first).value as? String, "1")
        XCTAssertEqual(ready(.last).value as? String, "7")
        ready(.playScope).tap()
        ready(.startPlay).tap()
        XCTAssertTrue(ready(.playView).isSelected)
        ready(.playView).tap()
        XCTAssertTrue(ready(.playView).wait(for: \.isSelected, toEqual: false, timeout: 3))
        ready(.playbackOptions).tap()
        XCTAssertFalse(ready(.playScope).isSelected)
        XCTAssertEqual(ready(.first).value as? String, "1")
        XCTAssertEqual(ready(.last).value as? String, "7")
    }

    func testCompactLightSections() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--fresh-profile", "--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        ready(.lightOrb).tap()
        let local = ready(.foldLocal)
        let shared = ready(.foldShared)
        let multiply = ready(.lightMultiply)
        let original = multiply.isSelected
        multiply.tap()
        XCTAssertTrue(multiply.wait(for: \.isSelected, toEqual: !original, timeout: 3))
        multiply.tap()
        XCTAssertTrue(multiply.wait(for: \.isSelected, toEqual: original, timeout: 3))
        let initialLocal = local.label
        let initialShared = shared.label
        let below = shared.frame.midY
        local.tap()
        XCTAssertTrue(shared.wait(for: \.isHittable, toEqual: true, timeout: 4))
        XCTAssertLessThan(shared.frame.midY, below - 20)
        XCTAssertNotEqual(local.label, initialLocal)
        XCTAssertEqual(shared.label, initialShared)
        shared.tap()
        XCTAssertNotEqual(shared.label, initialShared)
        local.tap()
        XCTAssertEqual(local.label, initialLocal)
        XCTAssertGreaterThan(shared.frame.midY, below + 20)
        shared.tap()
        XCTAssertEqual(shared.label, initialShared)
        XCTAssertEqual(shared.frame.midY, below, accuracy: 2)
    }

    func testCompactLightActionsAndResizablePanel() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        menu()
        ready(.next).tap()
        ready(.alignShortcut).tap()
        ready(.alignApply).tap()
        ready(.poseShortcut).tap()
        ready(.cancelPose).tap()
        ready(.lightOrb).tap()
        let button = ready(.alignButton)
        let width = button.frame.width
        let spacing = item(.poseButton).frame.midX - button.frame.midX
        let grip = ready(.panelCorner)
        let origin = grip.coordinate(withNormalizedOffset: CGVector(dx: 0.35, dy: 0.65))
        origin.press(forDuration: 0.15, thenDragTo: origin.withOffset(CGVector(dx: -65, dy: -50)))
        XCTAssertTrue(button.wait(for: \.isHittable, toEqual: true, timeout: 5))
        XCTAssertEqual(button.frame.width, width, accuracy: 1)
        XCTAssertEqual(item(.poseButton).frame.midX - button.frame.midX, spacing, accuracy: 2)
        XCTAssertEqual(item(.poseButton).frame.midY, button.frame.midY, accuracy: 1)
        XCTAssertGreaterThanOrEqual(item(.poseButton).frame.minX, button.frame.maxX - 1)
        ready(.lightOrb).tap()
        XCTAssertTrue(button.waitForNonExistence(timeout: 5))
        XCTAssertTrue(ready(.alignShortcut).isHittable)
        ready(.lightOrb).tap()
        XCTAssertEqual(ready(.alignButton).frame.width, width, accuracy: 1)
        XCTAssertEqual(item(.poseButton).frame.midX - button.frame.midX, spacing, accuracy: 2)
        XCTAssertEqual(item(.poseButton).frame.midY, button.frame.midY, accuracy: 1)
        XCTAssertGreaterThanOrEqual(item(.poseButton).frame.minX, button.frame.maxX - 1)
    }

    func testTimelineModesAndPaper() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        menu()
        ready(.timeline).tap()
        let mode = ready(.timelineMode)
        let bounds = mode.frame
        XCTAssertEqual(mode.label, "Preview")
        XCTAssertFalse(mode.isSelected)
        mode.tap()
        XCTAssertTrue(mode.wait(for: \.isSelected, toEqual: true, timeout: 3))
        XCTAssertEqual(mode.label, "Sheet edit")
        XCTAssertEqual(mode.frame, bounds)
        mode.tap()
        XCTAssertTrue(mode.wait(for: \.isSelected, toEqual: false, timeout: 3))
        XCTAssertEqual(mode.label, "Preview")
        XCTAssertEqual(mode.frame, bounds)
        XCTAssertTrue(ready(.applyWorkspace).isHittable)
        let eye = ready(.paperEye)
        let original = eye.label
        eye.tap()
        XCTAssertTrue(eye.wait(for: \.label, toEqual: "Show · Paper color", timeout: 3))
        eye.tap()
        XCTAssertTrue(eye.wait(for: \.label, toEqual: original, timeout: 3))
        let level = ready(.paperOpacity)
        level.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()
        let value = Double((level.value as? String ?? "").replacingOccurrences(of: "%", with: "")) ?? -1
        XCTAssertTrue((45...55).contains(value), "Unexpected paper opacity \(String(describing: level.value))")
        let record = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        record.name = "Timeline modes and paper"
        record.lifetime = .keepAlways
        add(record)
    }

    func testTrackOverlayTintAndOpacity() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        menu()
        ready(.timeline).tap()
        ready(.trackOverlays).tap()
        XCTAssertTrue(ready(.firstTrackFull).isSelected)
        ready(.firstTrackOpacity).coordinate(withNormalizedOffset: CGVector(dx: 0.4, dy: 0.5)).tap()
        ready(.firstTrackTint).tap()
        ready(.redTint).tap()
        XCTAssertTrue(ready(.firstTrackMono).isSelected)
        ready(.firstTrackHalf).tap()
        XCTAssertTrue(ready(.firstTrackHalf).isSelected)
        let view = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        view.name = "Track preview popover"
        view.lifetime = .keepAlways
        add(view)
        ready(.trackClose).tap()
        XCTAssertTrue(item(.trackClose).waitForNonExistence(timeout: 3))
        ready(.trackOverlays).tap()
        XCTAssertTrue(ready(.firstTrackHalf).isSelected)
        ready(.trackReset).tap()
        XCTAssertTrue(ready(.firstTrackFull).isSelected)
        ready(.trackClose).tap()
    }

    func testDraggingTimelineToSideKeepsScopeAndZoom() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--demo", "--settings", ""]
        app.launch()
        let paper = ready(.paper)
        let orb = app.descendants(matching: .any)
            .matching(NSPredicate(format: "label BEGINSWITH %@", "Timeline · Drag")).firstMatch
        XCTAssertTrue(orb.waitForExistence(timeout: 5))
        let side = paper.coordinate(withNormalizedOffset: CGVector(dx: 0.04, dy: 0.5))
        orb.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5))
            .press(forDuration: 0.1, thenDragTo: side)
        let zoom = ready(.zoom)
        XCTAssertLessThan(zoom.frame.maxX, paper.frame.midX)
        zoom.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()
        let level = Double(ready(.zoom).value as? String ?? "") ?? -1
        XCTAssertTrue((0.3...0.7).contains(level))
        ready(.playView).tap()
        XCTAssertTrue(ready(.playView).wait(for: \.isSelected, toEqual: true, timeout: 3))
        ready(.playView).tap()
        XCTAssertTrue(ready(.playView).wait(for: \.isSelected, toEqual: false, timeout: 3))
    }

    func testXsheetHistoryAndPersistentMenu() {
        start(true)
        ready(.next).tap()
        ready(.xsheet).tap()
        ready(.grid)
        ready(.undoSheet, enabled: false)
        ready(.fill).tap()
        ready(.apply).tap()
        // The demo contains an exposure on every frame. Filling on twos needs confirmation.
        XCTAssertTrue(ready(.apply).wait(for: \.label, toEqual: "Overwrite", timeout: 3))
        ready(.apply).tap()
        ready(.undoSheet)
        ready(.undo).tap()
        ready(.redoSheet)
        ready(.redo).tap()
        ready(.undoSheet)
        ready(.grid).tap(withNumberOfTaps: 1, numberOfTouches: 2)
        ready(.redoSheet)
        ready(.grid).tap(withNumberOfTaps: 1, numberOfTouches: 3)
        ready(.undoSheet)
        ready(.paperTab).tap()
        ready(.paper)
    }

    func testCanvasHoldOpensOrbPickerWithoutDrawing() {
        start(true)
        let paper = ready(.paper)
        paper.coordinate(withNormalizedOffset: CGVector(dx: 0.48, dy: 0.47)).press(forDuration: 0.8)
        let picker = ready(.ring)
        XCTAssertEqual(picker.label, "Add orb")
        picker.coordinate(withNormalizedOffset: CGVector(dx: 0.86, dy: 0.82)).tap()
        XCTAssertTrue(picker.waitForNonExistence(timeout: 3))
        ready(.paper)
        if !item(.undo).exists { menu() }
        ready(.undo, enabled: false)
    }

    func testCancelColorPreviewReturnsToDrawing() {
        start(true)
        ready(.settings).tap()
        ready(.openColor).tap()
        ready(.proof)
        ready(.preview, enabled: false)
        ready(.cancelColor).tap()
        ready(.paper)
        ready(.undo, enabled: false)
    }

    func testCompactExportAndFilters() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--settings", "", "--demo"]
        app.launch()
        menu()
        func choose(_ button: XCUIElement, _ title: String) {
            button.tap()
            let row = app.buttons[title].firstMatch
            XCTAssertTrue(row.waitForExistence(timeout: 4))
            row.tap()
        }
        choose(ready(.export), "JPEG…")
        XCTAssertEqual(ready(.stillFormat).value as? String, "JPEG")
        ready(.cancelStill).tap()
        let filters = app.buttons.matching(NSPredicate(format: "label == %@", "Filter")).firstMatch
        XCTAssertTrue(filters.waitForExistence(timeout: 5))
        choose(filters, "Layer filters…")
        ready(.cancelFilters).tap()
        ready(.paper)
    }

    func testCompactHomeAndMovieDefaults() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--settings", "", "--demo"]
        app.launch()
        menu()
        ready(.home).tap()
        ready(.backToWorkspace).tap()
        menu()
        ready(.project).tap()
        ready(.movie).tap()
        XCTAssertTrue(ready(.wholeSheet).isSelected)
        XCTAssertFalse(ready(.sound).isSelected)
        XCTAssertTrue(ready(.movieShadow).isSelected)
        ready(.cancelMovie).tap()
        ready(.paper)
    }

    func testFinishProfilesSeparateShadowAndCorrections() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--settings", "", "--demo"]
        app.launch()
        menu()
        ready(.project).tap()
        ready(.finish).tap()
        XCTAssertTrue(ready(.coreSheet).isSelected)
        ready(.animationStyle).tap()
        XCTAssertTrue(ready(.outputShadow).isSelected)
        XCTAssertFalse(ready(.outputCorrection).isSelected)
        ready(.outputCorrection).tap()
        XCTAssertTrue(ready(.outputCorrection).isSelected)
        ready(.cancelFinish).tap()
        ready(.discardSettings).tap()
        ready(.animationStyle).tap()
        XCTAssertTrue(ready(.outputShadow).isSelected)
        XCTAssertFalse(ready(.outputCorrection).isSelected)
        ready(.cancelFinish).tap()
        ready(.cancelFinish).tap()
        ready(.paper)
    }

    func testEditRegistrationFromFiles() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--compact", "--language", "en", "--settings", ""]
        app.launch()
        ready(.newCut).tap()
        ready(.confirm).tap()
        menu()
        ready(.browseFiles).tap()
        func row(_ row: Int, number: Bool = false) {
            let body = ready(.fileRows)
            let size = body.frame.size
            let point = CGVector(dx: (number ? size.width - 148 : 48) / size.width,
                                 dy: (CGFloat(row) * 37 + 18) / size.height)
            body.coordinate(withNormalizedOffset: point).tap()
        }
        // New cuts have BG and Inbetween as their first two folders.
        row(1)
        row(0)
        row(0, number: true)
        let field = ready(.fileField)
        XCTAssertEqual(field.value as? String, "1")
        field.tap()
        field.typeText(XCUIKeyboardKey.delete.rawValue + "a0.5")
        XCTAssertEqual(field.value as? String, "a0.5")
        ready(.saveFileEdit).tap()
        let saved = XCTNSPredicateExpectation(predicate: NSPredicate(format: "label CONTAINS %@", "a0.5"),
                                              object: ready(.fileStatus))
        wait(for: [saved], timeout: 10)
        row(0, number: true)
        XCTAssertEqual(ready(.fileField).value as? String, "a0.5")
    }

    func testDisplayAndPenCalibrationPages() {
        start(true)
        ready(.settings).tap()
        ready(.display).tap()
        let preview = ready(.linePreview)
        XCTAssertTrue(preview.isHittable)
        if !item(.frost).exists || !item(.frost).isHittable {
            let zone = preview.coordinate(withNormalizedOffset: CGVector(dx: 0, dy: 0.5))
                .withOffset(CGVector(dx: -54, dy: 287))
            zone.press(forDuration: 0.08, thenDragTo: zone.withOffset(CGVector(dx: 0, dy: -256)))
        }
        XCTAssertTrue(ready(.glassScope).isHittable)
        ready(.frost).coordinate(withNormalizedOffset: CGVector(dx: 0.37, dy: 0.5)).tap()
        ready(.penPage).tap()
        for button in [Control.openPressure, Control.openTilt] {
            ready(button).tap()
            XCTAssertTrue(ready(.devicePicker).isHittable)
            XCTAssertTrue(ready(.eraserMode).isHittable)
            XCTAssertTrue(ready(.autoTablet).isSelected)
            ready(.autoTablet).tap()
            XCTAssertFalse(ready(.autoTablet).isSelected)
            ready(.cancelPressure).tap()
        }
    }

    func testEditCutStructureOnTablet() {
        start(false)
        ready(.newCut).tap()
        XCTAssertTrue(ready(.cutTemplate).isHittable)
        XCTAssertTrue(ready(.cutImport).isHittable)
        ready(.editCutTracks).tap()
        ready(.cutNewFolder).tap()
        ready(.cutNewTrack).tap()
        XCTAssertTrue(ready(.cutParent).isHittable)
        XCTAssertTrue(ready(.cutTarget).isHittable)
        ready(.cutApply).tap()
        XCTAssertTrue(ready(.cutDestination).isHittable)
        XCUIDevice.shared.orientation = .portrait
        ready(.editCutTracks).tap()
        XCTAssertTrue(ready(.cutNewCamera).isHittable)
        ready(.cutDismiss).tap()
        XCTAssertTrue(ready(.cutDestination).isHittable)
        XCTAssertTrue(ready(.confirm).isHittable)
    }

    func testCreateSaveAndExportCut() {
        start(false)
        ready(.newCut).tap()
        ready(.confirm).tap()
        menu()
        ready(.save).tap()
        // A new shot already has its own working directory and native sheet.
        XCTAssertFalse(item(.confirm).exists)
        ready(.project).tap()
        ready(.exportProject).tap()
        ready(.selectTracks).tap()
        ready(.clearTracks).tap()
        ready(.acceptTracks,enabled: false)
        ready(.currentTrack).tap()
        XCTAssertTrue(ready(.animationTrackA).isSelected)
        ready(.acceptTracks).tap()
        ready(.confirm).tap()
        XCTAssertTrue(ready(.dialogTitle).wait(for: \.label, toEqual: "Cut exported", timeout: 10))
        ready(.confirm).tap()
        ready(.paper)
    }
}
#endif
