import AppKit
import XCTest
@testable import TailRemote

@MainActor
final class DirectShareCardTokenTests: XCTestCase {
    private func makeState(
        token: String,
        pinned: Bool,
        totp: Bool = false,
        code: String = "",
        secondsLeft: Int = TOTP.period,
        interfaces: [DirectNetworkInterface] = []
    ) -> HubState {
        HubState(
            languageCode: "en",
            deviceName: "Test Mac",
            remoteURL: nil,
            networkError: nil,
            displayError: nil,
            screenRecording: true,
            accessibility: true,
            launchAtLogin: false,
            lockScreenAccess: false,
            connections: 0,
            peers: [],
            incomingPeerIDs: [],
            connectingPeerIDs: [],
            wakingPeerIDs: [],
            peerWakeFeedback: [:],
            copiedPeerID: nil,
            discovering: false,
            discoveryError: nil,
            copied: false,
            directEnabled: true,
            directPort: DirectNetworkConfig.defaultPort,
            directToken: token,
            directTokenPinned: pinned,
            directTOTPEnabled: totp,
            directTOTPCode: code,
            directTOTPSecondsLeft: secondsLeft,
            directInterfaces: interfaces,
            selectedDirectAddress: "",
            directError: nil,
            directCopied: false,
            shareTab: .direct,
            aiCopiedTarget: nil,
            appVersion: "dev"
        )
    }

    private func collectButtons(_ view: NSView, into out: inout [ModernButton]) {
        for subview in view.subviews {
            if let button = subview as? ModernButton { out.append(button) }
            collectButtons(subview, into: &out)
        }
    }

    private func buttonTitles(_ button: NSView) -> [String] {
        var titles: [String] = []
        for subview in button.subviews {
            if let field = subview as? NSTextField, !field.stringValue.isEmpty { titles.append(field.stringValue) }
            titles.append(contentsOf: buttonTitles(subview))
        }
        return titles
    }

    private func makeCard() -> DirectShareCard {
        _ = NSApplication.shared
        return DirectShareCard()
    }

    func testDirectCardUsesDefaultPortAndManualTokenPill() throws {
        let card = makeCard()
        let lang = AppLanguage.shared
        card.update(state: makeState(token: "MYROOM24", pinned: true), lang: lang)

        XCTAssertTrue((card.portPill.customAccessibilityLabel ?? "").contains("\(lang.t("direct.portTitle")) :\(DirectNetworkConfig.defaultPort)"))
        XCTAssertEqual(card.tokenPill.customAccessibilityValue as? String, "MYROOM24")
        XCTAssertTrue(card.tokenPill.isPill)
    }

    func testTOTPModeHidesTheRollingCodeAndCopiesTheAddress() throws {
        let card = makeCard()
        let lang = AppLanguage.shared
        let code = try XCTUnwrap(TOTP.currentCode(token: "MYROOM24"))
        let lan = DirectNetworkInterface(name: "en0", address: "192.168.60.35", label: "en0 192.168.60.35")
        card.update(state: makeState(token: "MYROOM24", pinned: true, totp: true, code: code, interfaces: [lan]), lang: lang)

        var labels: [String] = []
        func walk(_ view: NSView) {
            for subview in view.subviews {
                if let field = subview as? NSTextField, !field.stringValue.isEmpty { labels.append(field.stringValue) }
                walk(subview)
            }
        }
        walk(card.view)
        XCTAssertFalse(labels.contains(code), "the card must never print the rolling passcode")
        XCTAssertTrue(labelWidths(in: card.codePill) { $0.contains("\u{00b7}") }.isEmpty, "the pill shows no dots: it never hints at the code")
        XCTAssertTrue(labels.contains(lang.t("direct.codeTitle")))
        XCTAssertTrue(
            labels.contains { $0.range(of: "^\u{21BB} \\d{2}s$", options: .regularExpression) != nil },
            "the countdown stays two digits wide so the pill never jitters"
        )
        XCTAssertNil(card.codePill.customAccessibilityValue as? String, "the accessibility value must not carry the code")
        XCTAssertTrue((card.codePill.toolTip ?? "").contains(lang.t("direct.codeCopyHelp")))

        var buttons: [ModernButton] = []
        collectButtons(card.view, into: &buttons)
        let copy = try XCTUnwrap(buttons.first { $0.variant == .primary })
        XCTAssertEqual(
            buttonTitles(copy).last,
            lang.t("direct.copyAddress"),
            "with 2FA on, the main button copies the address"
        )
        XCTAssertTrue(copy.isEnabled, "the address is available, so the copy button is enabled")
        XCTAssertEqual(
            buttons.filter { buttonTitles($0).last == lang.t("direct.copyAddress") }.count,
            1,
            "the code pill should not carry a second copy-address button"
        )
    }

    func testCodePillSitsOnTheTokenRowAndCopiesOnClick() throws {
        let card = makeCard()
        let lang = AppLanguage.shared
        card.update(state: makeState(token: "MYROOM24", pinned: true, totp: true, code: "123456"), lang: lang)

        let row = try XCTUnwrap(card.tokenPill.superview)
        XCTAssertTrue(row === card.codePill.superview, "the code pill shares the token row")
        let stack = try XCTUnwrap(row as? NSStackView)
        let tokenIndex = try XCTUnwrap(stack.arrangedSubviews.firstIndex(of: card.tokenPill))
        let codeIndex = try XCTUnwrap(stack.arrangedSubviews.firstIndex(of: card.codePill))
        XCTAssertLessThan(tokenIndex, codeIndex, "the code pill follows the token pill on the same line")

        var copied = false
        card.onCopyCode = { copied = true }
        card.codePill.performPrimaryAction()
        XCTAssertTrue(copied, "clicking the pill copies the passcode")

        card.update(state: makeState(token: "MYROOM24", pinned: true, totp: true, code: "123456"), lang: lang)
        var labels: [String] = []
        func walk(_ view: NSView) {
            for subview in view.subviews {
                if let field = subview as? NSTextField, !field.stringValue.isEmpty { labels.append(field.stringValue) }
                walk(subview)
            }
        }
        walk(card.view)
        XCTAssertTrue(labels.contains(lang.t("share.copied")), "the pill confirms the copy without revealing the code")
        XCTAssertFalse(labels.contains("123456"))
    }

    private func makeWindowedCard(width: CGFloat = HubTheme.windowWidth - 68) -> (DirectShareCard, NSWindow) {
        // 500 pt window - 18 pt body insets - 16 pt card padding = the width the card really gets.
        let card = makeCard()
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: width, height: 460),
            styleMask: [.titled, .fullSizeContentView],
            backing: .buffered,
            defer: false
        )
        window.contentView!.addSubview(card.view)
        NSLayoutConstraint.activate([
            card.view.leadingAnchor.constraint(equalTo: window.contentView!.leadingAnchor),
            card.view.trailingAnchor.constraint(equalTo: window.contentView!.trailingAnchor),
            card.view.topAnchor.constraint(equalTo: window.contentView!.topAnchor),
        ])
        return (card, window)
    }

    private func assertNoEllipsis(_ pill: NSView, file: StaticString = #filePath, line: UInt = #line) {
        var fields: [NSTextField] = []
        func walk(_ host: NSView) {
            for subview in host.subviews {
                if let field = subview as? NSTextField, !field.stringValue.isEmpty { fields.append(field) }
                walk(subview)
            }
        }
        walk(pill)
        XCTAssertFalse(fields.isEmpty, "the pill needs labels to measure")
        for field in fields {
            XCTAssertGreaterThanOrEqual(
                field.frame.width,
                field.intrinsicContentSize.width - 0.5,
                "\(field.stringValue) must not be truncated",
                file: file,
                line: line
            )
        }
    }

    private func labelWidths(in view: NSView, matching: (String) -> Bool) -> [CGFloat] {
        var widths: [CGFloat] = []
        func walk(_ host: NSView) {
            for subview in host.subviews {
                if let field = subview as? NSTextField, matching(field.stringValue) { widths.append(field.frame.width) }
                walk(subview)
            }
        }
        walk(view)
        return widths
    }

    func testTokenRowStaysReadableBesideTheQRBadge() throws {
        let previousCode = AppLanguage.shared.overrideCode
        AppLanguage.shared.overrideCode = "zh-Hans"
        defer { AppLanguage.shared.overrideCode = previousCode }
        let lang = AppLanguage.shared
        let lan = DirectNetworkInterface(name: "en0", address: "192.168.60.35", label: "LAN · 192.168.60.35")
        let (card, window) = makeWindowedCard()
        card.update(
            state: makeState(token: "A3K9M7", pinned: true, totp: true, code: "123456", secondsLeft: 14, interfaces: [lan]),
            lang: lang
        )
        window.layoutIfNeeded()

        let row = try XCTUnwrap(card.tokenPill.superview)
        XCTAssertGreaterThanOrEqual(row.frame.width, 216, "the token row keeps its floor next to the QR badge")
        XCTAssertLessThanOrEqual(row.frame.width, DirectShareCard.tokenRowMaxFloor, "the row never crowds out the QR badge")
        XCTAssertGreaterThanOrEqual(card.tokenPill.frame.width, 88, "the token pill keeps room for the code")
        XCTAssertGreaterThanOrEqual(card.codePill.frame.width, DirectShareCard.codePillMinWidth, "the caption and the countdown keep room")
        XCTAssertLessThanOrEqual(card.tokenPill.frame.width, 232)

        XCTAssertTrue(labelWidths(in: card.codePill) { $0.contains("\u{00b7}") }.isEmpty, "no masked glyphs are laid out inside the pill")
        let timerWidths = labelWidths(in: card.view) { $0.range(of: "^↻ \\d{2}s$", options: .regularExpression) != nil }
        XCTAssertFalse(timerWidths.isEmpty)
        XCTAssertTrue(timerWidths.allSatisfy { $0 > 20 }, "the countdown stays readable")
        let tokenWidths = labelWidths(in: card.view) { $0 == "A3K9M7" }
        XCTAssertTrue(tokenWidths.allSatisfy { $0 > 30 }, "the token stays readable on the same line")
        assertNoEllipsis(card.tokenPill)
        assertNoEllipsis(card.codePill)
    }

    func testLongTokenTruncatesWithoutCrushingTheCodePill() throws {
        let previousCode = AppLanguage.shared.overrideCode
        AppLanguage.shared.overrideCode = "zh-Hans"
        defer { AppLanguage.shared.overrideCode = previousCode }
        let lang = AppLanguage.shared
        let lan = DirectNetworkInterface(name: "en0", address: "192.168.60.35", label: "LAN · 192.168.60.35")
        let (card, window) = makeWindowedCard()
        card.update(
            state: makeState(token: "ABCDEFGHIJKLMNOP", pinned: true, totp: true, code: "123456", interfaces: [lan]),
            lang: lang
        )
        window.layoutIfNeeded()

        XCTAssertGreaterThanOrEqual(card.tokenPill.frame.width, 88)
        XCTAssertLessThanOrEqual(card.tokenPill.frame.width, 232)
        XCTAssertGreaterThanOrEqual(card.codePill.frame.width, DirectShareCard.codePillMinWidth, "a long token must not steal the passcode pill")
    }

    func testTwoStepSwitchDoesNotMoveTheControls() throws {
        let previousCode = AppLanguage.shared.overrideCode
        AppLanguage.shared.overrideCode = "zh-Hans"
        defer { AppLanguage.shared.overrideCode = previousCode }
        let lang = AppLanguage.shared
        let lan = DirectNetworkInterface(name: "en0", address: "192.168.60.35", label: "LAN · 192.168.60.35")
        let (card, window) = makeWindowedCard()
        card.update(state: makeState(token: "A3K9M7", pinned: true, totp: false, interfaces: [lan]), lang: lang)
        window.layoutIfNeeded()
        let row = try XCTUnwrap(card.tokenPill.superview)
        let closedRow = row.frame
        let closedPill = card.tokenPill.frame
        let closedHeight = card.view.frame.height
        let closedQR = qrFrame(in: card.view)

        card.update(
            state: makeState(token: "A3K9M7", pinned: true, totp: true, code: "123456", secondsLeft: 14, interfaces: [lan]),
            lang: lang
        )
        window.layoutIfNeeded()

        XCTAssertFalse(card.codePill.isHidden, "the code pill appears once two-step verification is on")
        XCTAssertEqual(row.frame.width, closedRow.width, accuracy: 0.5, "the token row keeps its width")
        XCTAssertEqual(card.tokenPill.frame.origin.x, closedPill.origin.x, accuracy: 0.5, "the token pill does not slide")
        XCTAssertEqual(card.tokenPill.frame.width, closedPill.width, accuracy: 0.5, "the token pill keeps its size")
        XCTAssertEqual(card.view.frame.height, closedHeight, accuracy: 0.5, "the card does not grow when 2FA is switched")
        XCTAssertEqual(qrFrame(in: card.view), closedQR, "the QR badge keeps its plate, so nothing shifts")
    }

    /// The QR plate is the only square the card lays out at badge size, so that is how the test finds it.
    private func qrFrame(in view: NSView) -> NSRect {
        var found: NSRect?
        func walk(_ host: NSView) {
            for subview in host.subviews {
                let frame = subview.frame.integral
                if found == nil, frame.width >= 80, abs(frame.width - frame.height) < 0.5 { found = frame }
                walk(subview)
            }
        }
        walk(view)
        XCTAssertNotEqual(found, .zero, "the test window needs the QR plate")
        return found ?? .zero
    }

    func testPinnedTokenDisablesRotateAndKeepsLabeledPinButton() throws {
        let card = makeCard()
        let lang = AppLanguage.shared

        card.update(state: makeState(token: "MYROOM24", pinned: true), lang: lang)
        var buttons: [ModernButton] = []
        collectButtons(card.view, into: &buttons)

        let rotate = try XCTUnwrap(buttons.first { $0.variant == .icon })
        XCTAssertFalse(rotate.isEnabled, "rotate must be disabled while the token is fixed")
        XCTAssertEqual(rotate.toolTip, lang.t("direct.rotateHelpPinned"))

        let pin = try XCTUnwrap(buttons.first { $0.toolTip == lang.t("direct.pinHelpOn") })
        XCTAssertEqual(pin.variant, .success)
        XCTAssertFalse(pin.compact, "the fixed-token control must not be a compact icon button")
        XCTAssertFalse(buttonTitles(pin).isEmpty, "the fixed-token control needs a text label")
        XCTAssertEqual(pin.customAccessibilityValue as? Bool, true)

        let rotateIndex = try XCTUnwrap(buttons.firstIndex(of: rotate))
        let pinIndex = try XCTUnwrap(buttons.firstIndex(of: pin))
        XCTAssertNotEqual(rotateIndex, pinIndex)
    }

    func testUnpinnedTokenKeepsRotateEnabled() throws {
        let card = makeCard()
        let lang = AppLanguage.shared

        card.update(state: makeState(token: "A3K9M7", pinned: false), lang: lang)
        var buttons: [ModernButton] = []
        collectButtons(card.view, into: &buttons)

        let rotate = try XCTUnwrap(buttons.first { $0.variant == .icon })
        XCTAssertTrue(rotate.isEnabled)
        XCTAssertEqual(rotate.toolTip, lang.t("direct.rotateHelp"))

        let pin = try XCTUnwrap(buttons.first { $0.toolTip == lang.t("direct.pinHelpOff") })
        XCTAssertEqual(pin.variant, .secondary)
        XCTAssertFalse(pin.compact)
        XCTAssertFalse(buttonTitles(pin).isEmpty)
        XCTAssertEqual(pin.customAccessibilityValue as? Bool, false)
    }

    func testTokenEditorNormalizesTypedTokenOnApply() throws {
        _ = NSApplication.shared
        let lang = AppLanguage.shared
        var applied: String?
        let editor = TokenEditorViewController(
            initialToken: "",
            onApplyToken: { token, done in
                applied = token
                done(nil)
            },
            onDismiss: {}
        )
        _ = editor.view

        var fields: [NSTextField] = []
        func walk(_ view: NSView) {
            for subview in view.subviews {
                if let field = subview as? NSTextField, field.isEditable { fields.append(field) }
                walk(subview)
            }
        }
        walk(editor.view)
        let field = try XCTUnwrap(fields.first)
        XCTAssertEqual(field.stringValue, "")
        XCTAssertEqual(field.placeholderString, lang.t("direct.tokenPlaceholder"))

        field.stringValue = "my room-24"
        let action = try XCTUnwrap(field.action)
        XCTAssertTrue(NSApp.sendAction(action, to: field.target, from: field))
        XCTAssertEqual(applied, "MYROOM24")
    }

    func testTokenEditorRejectsInvalidToken() throws {
        _ = NSApplication.shared
        var applied: String?
        let editor = TokenEditorViewController(
            initialToken: "MYROOM24",
            onApplyToken: { token, done in
                applied = token
                done(nil)
            },
            onDismiss: {}
        )
        _ = editor.view

        var fields: [NSTextField] = []
        func walk(_ view: NSView) {
            for subview in view.subviews {
                if let field = subview as? NSTextField, field.isEditable { fields.append(field) }
                walk(subview)
            }
        }
        walk(editor.view)
        let field = try XCTUnwrap(fields.first)
        XCTAssertEqual(field.stringValue, "MYROOM24")

        field.stringValue = "ab/cd"
        let action = try XCTUnwrap(field.action)
        XCTAssertTrue(NSApp.sendAction(action, to: field.target, from: field))
        XCTAssertNil(applied, "invalid tokens must not reach the host")
    }
}
