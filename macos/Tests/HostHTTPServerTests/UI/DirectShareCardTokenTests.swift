import AppKit
import XCTest
@testable import TailRemote

@MainActor
final class DirectShareCardTokenTests: XCTestCase {
    private func makeState(token: String, pinned: Bool, totp: Bool = false, code: String = "") -> HubState {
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
            directTOTPSecondsLeft: TOTP.period,
            directInterfaces: [],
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

    func testTOTPModeShowsRollingCodeAndCopyAddressButton() throws {
        let card = makeCard()
        let lang = AppLanguage.shared
        let code = try XCTUnwrap(TOTP.currentCode(token: "MYROOM24"))
        card.update(state: makeState(token: "MYROOM24", pinned: true, totp: true, code: code), lang: lang)

        var labels: [String] = []
        func walk(_ view: NSView) {
            for subview in view.subviews {
                if let field = subview as? NSTextField, !field.stringValue.isEmpty { labels.append(field.stringValue) }
                walk(subview)
            }
        }
        walk(card.view)
        XCTAssertTrue(labels.contains(code), "the rolling passcode should be visible in the card")
        XCTAssertTrue(labels.contains(lang.t("direct.codeTitle")))
        XCTAssertTrue(labels.contains { $0.hasPrefix("\u{21BB}") }, "the countdown next to the code is expected")

        var buttons: [ModernButton] = []
        collectButtons(card.view, into: &buttons)
        let copy = try XCTUnwrap(buttons.first { $0.variant == .primary })
        XCTAssertEqual(buttonTitles(copy).last, lang.t("direct.copyCode"))
        let address = try XCTUnwrap(buttons.first { buttonTitles($0).last == lang.t("direct.copyAddress") })
        XCTAssertTrue(address.isEnabled)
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
