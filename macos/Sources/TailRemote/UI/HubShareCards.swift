import AppKit
import CoreImage.CIFilterBuiltins
import QuartzCore

// MARK: - QR Code Generator

enum QRCodeImage {
    private static let context = CIContext()

    static func make(from string: String) -> NSImage? {
        let filter = CIFilter.qrCodeGenerator()
        filter.message = string.data(using: .utf8)!
        filter.correctionLevel = "L"
        guard let output = filter.outputImage else { return nil }
        let extent = output.extent.integral
        let n = Int(extent.width)
        guard n >= 21, n == Int(extent.height) else { return nil }

        // Render 1-pixel-per-module bitmap (top-down RGBA8) to read module matrix.
        var pixels = [UInt8](repeating: 255, count: n * n * 4)
        context.render(
            output,
            toBitmap: &pixels,
            rowBytes: n * 4,
            bounds: extent,
            format: .RGBA8,
            colorSpace: CGColorSpaceCreateDeviceRGB()
        )

        // Crop CoreImage's outer quiet zone to the active QR module bounds.
        var minX = n, maxX = -1, minY = n, maxY = -1
        for y in 0..<n {
            for x in 0..<n where pixels[(y * n + x) * 4] < 128 {
                if x < minX { minX = x }
                if x > maxX { maxX = x }
                if y < minY { minY = y }
                if y > maxY { maxY = y }
            }
        }
        let q = maxX - minX + 1
        guard q >= 21, q == (maxY - minY + 1) else { return nil }

        let canvasSize: CGFloat = 352 // 4x of 88pt
        let m = canvasSize / CGFloat(q)
        guard let cgCtx = CGContext(
            data: nil,
            width: Int(canvasSize),
            height: Int(canvasSize),
            bitsPerComponent: 8,
            bytesPerRow: 0,
            space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        ) else { return nil }

        cgCtx.setAllowsAntialiasing(true)
        cgCtx.setShouldAntialias(true)
        let fg = CGColor(srgbRed: 0.11, green: 0.11, blue: 0.13, alpha: 1.0)
        cgCtx.setFillColor(fg)
        cgCtx.setStrokeColor(fg)

        // CIContext.render writes top-down (y=0 is top row).
        // After cropping to [minX...maxX, minY...maxY], the three 7x7 finder patterns
        // sit at top-left (0,0), top-right (q-7,0), and bottom-left (0,q-7).
        func isFinder(_ x: Int, _ y: Int) -> Bool {
            (x < 7 && y < 7) || (x >= q - 7 && y < 7) || (x < 7 && y >= q - 7)
        }

        // Draw non-finder modules cleanly (CGContext is bottom-up, so flip Y).
        let overlap: CGFloat = 0.25
        for y in 0..<q {
            for x in 0..<q {
                if isFinder(x, y) { continue }
                let sx = minX + x
                let sy = minY + y
                if pixels[(sy * n + sx) * 4] < 128 {
                    let rect = CGRect(
                        x: CGFloat(x) * m - overlap * 0.5,
                        y: CGFloat(q - 1 - y) * m - overlap * 0.5,
                        width: m + overlap,
                        height: m + overlap
                    )
                    cgCtx.fill(rect)
                }
            }
        }

        // Draw the three 7x7 finder patterns with only the outer-facing corner rounded.
        enum OuterCorner { case topLeft, topRight, bottomLeft }
        func oneCornerPath(_ r: CGRect, corner: OuterCorner, radius: CGFloat) -> CGPath {
            let p = CGMutablePath()
            let tl: CGFloat = corner == .topLeft ? radius : 0
            let tr: CGFloat = corner == .topRight ? radius : 0
            let bl: CGFloat = corner == .bottomLeft ? radius : 0
            p.move(to: CGPoint(x: r.minX + tl, y: r.maxY))
            p.addArc(tangent1End: CGPoint(x: r.maxX, y: r.maxY), tangent2End: CGPoint(x: r.maxX, y: r.minY), radius: tr)
            p.addArc(tangent1End: CGPoint(x: r.maxX, y: r.minY), tangent2End: CGPoint(x: r.minX, y: r.minY), radius: 0)
            p.addArc(tangent1End: CGPoint(x: r.minX, y: r.minY), tangent2End: CGPoint(x: r.minX, y: r.maxY), radius: bl)
            p.addArc(tangent1End: CGPoint(x: r.minX, y: r.maxY), tangent2End: CGPoint(x: r.maxX, y: r.maxY), radius: tl)
            p.closeSubpath()
            return p
        }

        let finders: [(Int, Int, OuterCorner)] = [
            (0, 0, .topLeft),
            (q - 7, 0, .topRight),
            (0, q - 7, .bottomLeft),
        ]
        cgCtx.setLineJoin(.miter)
        for (fx, fy, corner) in finders {
            let bx = CGFloat(fx) * m
            let by = CGFloat(q - fy - 7) * m
            let ringRect = CGRect(x: bx + 0.5 * m, y: by + 0.5 * m, width: 6 * m, height: 6 * m)
            cgCtx.setLineWidth(m)
            cgCtx.addPath(oneCornerPath(ringRect, corner: corner, radius: 2.0 * m))
            cgCtx.strokePath()

            let coreRect = CGRect(x: bx + 2 * m, y: by + 2 * m, width: 3 * m, height: 3 * m)
            cgCtx.addPath(oneCornerPath(coreRect, corner: corner, radius: 1.0 * m))
            cgCtx.fillPath()
        }

        guard let cg = cgCtx.makeImage() else { return nil }
        return NSImage(cgImage: cg, size: NSSize(width: canvasSize, height: canvasSize))
    }

    @MainActor
    static func makeCrispView(image: NSImage? = nil) -> NSView {
        let view = NSView()
        view.wantsLayer = true
        view.translatesAutoresizingMaskIntoConstraints = false
        view.layer?.magnificationFilter = .linear
        view.layer?.minificationFilter = .trilinear
        view.layer?.contentsGravity = .resizeAspect
        setCrispImage(image, on: view)
        return view
    }

    @MainActor
    static func setCrispImage(_ image: NSImage?, on view: NSView) {
        view.layer?.contents = image?.cgImage(forProposedRect: nil, context: nil, hints: nil)
    }
}

@MainActor
private struct QRCodeBadge {
    static let badgeSize: CGFloat = 88

    let view = ThemedView()
    private let qrView = QRCodeImage.makeCrispView()
    private var currentURL: String?

    private var sideWidth: NSLayoutConstraint?
    private var sideHeight: NSLayoutConstraint?

    init() {
        let width = view.widthAnchor.constraint(equalToConstant: Self.badgeSize)
        let height = view.heightAnchor.constraint(equalToConstant: Self.badgeSize)
        sideWidth = width
        sideHeight = height
        NSLayoutConstraint.activate([width, height])
        view.layer?.cornerRadius = 8
        view.layer?.cornerCurve = .continuous
        view.addSubview(qrView)
        qrView.pinCenter(in: view)
        // Relative to the badge so setPreferredSize keeps the quiet-zone inset in dark mode.
        let qrWidth = qrView.widthAnchor.constraint(equalTo: view.widthAnchor, multiplier: 1)
        let qrHeight = qrView.heightAnchor.constraint(equalTo: view.heightAnchor, multiplier: 1)
        NSLayoutConstraint.activate([qrWidth, qrHeight])
        view.onAppearance = { container, dark in
            container.layer?.backgroundColor = dark ? NSColor.white.cgColor : nil
            // Inset the matrix by 4 pt on each side in dark mode so the white plate has a border.
            qrWidth.constant = dark ? -8 : 0
            qrHeight.constant = dark ? -8 : 0
        }
    }

    /// A `otpauth://` enrollment payload is far longer than a one-click link, so its QR matrix is
    /// denser and needs a bigger badge to stay scannable.
    mutating func setPreferredSize(_ size: CGFloat) {
        guard let sideWidth, let sideHeight, sideWidth.constant != size else { return }
        sideWidth.constant = size
        sideHeight.constant = size
    }

    mutating func update(url: String?) {
        if let url {
            if url != currentURL {
                currentURL = url
                let image = QRCodeImage.make(from: url)
                QRCodeImage.setCrispImage(image, on: qrView)
                view.isHidden = (image == nil)
            }
        } else {
            currentURL = nil
            QRCodeImage.setCrispImage(nil, on: qrView)
            view.isHidden = true
        }
    }
}

@MainActor
private func configureShareCopyButton(_ button: ModernButton, copied: Bool, lang: AppLanguage) {
    button.variant = copied ? .success : .primary
    button.setStableWidth(
        forTitles: [lang.t("share.copyLink"), lang.t("share.copied")],
        leadingSymbols: ["link", "checkmark"]
    )
    button.configure(
        title: copied ? lang.t("share.copied") : lang.t("share.copyLink"),
        leadingSymbol: copied ? "checkmark" : "link"
    )
}

@MainActor
private func configureCopyButton(
    _ button: ModernButton,
    copied: Bool,
    lang: AppLanguage,
    title: String,
    leadingSymbol: String
) {
    button.variant = copied ? .success : .primary
    button.setStableWidth(
        forTitles: [title, lang.t("share.copied")],
        leadingSymbols: [leadingSymbol, "checkmark"]
    )
    button.configure(
        title: copied ? lang.t("share.copied") : title,
        leadingSymbol: copied ? "checkmark" : leadingSymbol
    )
}

@MainActor
func configureAICopyButton(_ button: ModernButton, copied: Bool, lang: AppLanguage) {
    button.variant = copied ? .success : .secondary
    button.configure(
        title: copied ? lang.t("ai.copied") : lang.t("ai.copy"),
        leadingSymbol: copied ? "checkmark" : "doc.on.doc"
    )
}

// MARK: - Port Editor Popover

final class PortEditorViewController: NSViewController {
    private let initialPort: UInt16
    private let onApplyPort: (UInt16, @escaping @MainActor (String?) -> Void) -> Void
    private let onDismiss: () -> Void

    private let titleLabel = HubTheme.makeLabel("", size: 12.5, weight: .semibold)
    private let textField = NSTextField()
    private let applyButton = ModernButton(variant: .primary, compact: true)
    private let footnoteLabel = HubTheme.makeLabel("", size: 11, color: .secondaryLabelColor, singleLine: false)
    private var isApplying = false
    private var applyGen: UInt64 = 0

    init(
        initialPort: UInt16,
        onApplyPort: @escaping (UInt16, @escaping @MainActor (String?) -> Void) -> Void,
        onDismiss: @escaping () -> Void
    ) {
        self.initialPort = initialPort
        self.onApplyPort = onApplyPort
        self.onDismiss = onDismiss
        super.init(nibName: nil, bundle: nil)
    }

    required convenience init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let lang = AppLanguage.shared
        let container = NSView()
        container.translatesAutoresizingMaskIntoConstraints = false

        titleLabel.stringValue = lang.t("direct.portTitle")

        textField.translatesAutoresizingMaskIntoConstraints = false
        textField.bezelStyle = .roundedBezel
        textField.font = NSFont.monospacedSystemFont(ofSize: 12.5, weight: .regular)
        textField.placeholderString = String(DirectNetworkConfig.defaultPort)
        textField.stringValue = String(initialPort)
        textField.target = self
        textField.action = #selector(submitDraftAction(_:))
        (textField.cell as? NSTextFieldCell)?.sendsActionOnEndEditing = false
        textField.pinSize(width: 96)

        applyButton.configure(title: lang.t("direct.portApply"))
        applyButton.onClick = { [weak self] in self?.submitDraft() }

        let inputRow = HubTheme.makeStack([textField, applyButton], orientation: .horizontal, alignment: .centerY, spacing: 8)
        footnoteLabel.stringValue = lang.t("direct.portHint")
        footnoteLabel.preferredMaxLayoutWidth = 196

        let stack = HubTheme.makeStack([titleLabel, inputRow, footnoteLabel], orientation: .vertical, alignment: .leading, spacing: 10)
        container.addSubview(stack)
        container.pinSize(width: 224)
        stack.pinEdges(to: container, inset: 14)

        self.view = container
    }

    override func viewWillDisappear() {
        super.viewWillDisappear()
        applyGen &+= 1
    }

    func setError(_ message: String?) {
        if let message {
            footnoteLabel.stringValue = message
            footnoteLabel.textColor = .systemOrange
        } else {
            footnoteLabel.stringValue = AppLanguage.shared.t("direct.portHint")
            footnoteLabel.textColor = .secondaryLabelColor
        }
    }

    @objc private func submitDraftAction(_ sender: Any?) {
        submitDraft()
    }

    private func submitDraft() {
        guard !isApplying else { return }
        let lang = AppLanguage.shared
        let trimmed = textField.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let num = Int(trimmed), (1024...65535).contains(num),
              num != Int(TSAccess.localPort), num != TSAccess.remotePort else {
            setError(lang.t("direct.portInvalid"))
            return
        }
        isApplying = true
        applyButton.isEnabled = false
        applyGen &+= 1
        let gen = applyGen
        onApplyPort(UInt16(num)) { [weak self] err in
            guard let self else { return }
            self.isApplying = false
            self.applyButton.isEnabled = true
            guard self.applyGen == gen, self.isViewLoaded, self.view.window != nil else { return }
            if let err {
                self.setError(err)
            } else {
                self.setError(nil)
                self.onDismiss()
            }
        }
    }
}

// MARK: - Token Editor Popover

final class TokenEditorViewController: NSViewController {
    private let initialToken: String
    private let onApplyToken: (String, @escaping @MainActor (String?) -> Void) -> Void
    private let onDismiss: () -> Void

    private let titleLabel = HubTheme.makeLabel("", size: 12.5, weight: .semibold)
    private let textField = NSTextField()
    private let applyButton = ModernButton(variant: .primary, compact: true)
    private let footnoteLabel = HubTheme.makeLabel("", size: 11, color: .secondaryLabelColor, singleLine: false)
    private var isApplying = false
    private var applyGen: UInt64 = 0

    init(
        initialToken: String,
        onApplyToken: @escaping (String, @escaping @MainActor (String?) -> Void) -> Void,
        onDismiss: @escaping () -> Void
    ) {
        self.initialToken = initialToken
        self.onApplyToken = onApplyToken
        self.onDismiss = onDismiss
        super.init(nibName: nil, bundle: nil)
    }

    required convenience init?(coder: NSCoder) { fatalError() }

    override func loadView() {
        let lang = AppLanguage.shared
        let container = NSView()
        container.translatesAutoresizingMaskIntoConstraints = false

        titleLabel.stringValue = lang.t("direct.tokenSetTitle")

        textField.translatesAutoresizingMaskIntoConstraints = false
        textField.bezelStyle = .roundedBezel
        textField.font = NSFont.monospacedSystemFont(ofSize: 12.5, weight: .regular)
        textField.placeholderString = lang.t("direct.tokenPlaceholder")
        textField.stringValue = initialToken
        textField.target = self
        textField.action = #selector(submitDraftAction(_:))
        (textField.cell as? NSTextFieldCell)?.sendsActionOnEndEditing = false
        textField.pinSize(width: 148)
        textField.setAccessibilityLabel(lang.t("direct.tokenSetTitle"))

        applyButton.configure(title: lang.t("direct.portApply"))
        applyButton.onClick = { [weak self] in self?.submitDraft() }

        let inputRow = HubTheme.makeStack([textField, applyButton], orientation: .horizontal, alignment: .centerY, spacing: 8)
        footnoteLabel.stringValue = lang.t("direct.tokenHint")
        footnoteLabel.preferredMaxLayoutWidth = 240

        let stack = HubTheme.makeStack([titleLabel, inputRow, footnoteLabel], orientation: .vertical, alignment: .leading, spacing: 10)
        container.addSubview(stack)
        container.pinSize(width: 268)
        stack.pinEdges(to: container, inset: 14)

        self.view = container
    }

    override func viewWillDisappear() {
        super.viewWillDisappear()
        applyGen &+= 1
    }

    func setError(_ message: String?) {
        if let message {
            footnoteLabel.stringValue = message
            footnoteLabel.textColor = .systemOrange
        } else {
            footnoteLabel.stringValue = AppLanguage.shared.t("direct.tokenHint")
            footnoteLabel.textColor = .secondaryLabelColor
        }
    }

    @objc private func submitDraftAction(_ sender: Any?) {
        submitDraft()
    }

    private func submitDraft() {
        guard !isApplying else { return }
        let lang = AppLanguage.shared
        guard let token = DirectNetworkConfig.normalizedManualToken(textField.stringValue) else {
            setError(lang.t("direct.tokenInvalid"))
            return
        }
        isApplying = true
        applyButton.isEnabled = false
        applyGen &+= 1
        let gen = applyGen
        onApplyToken(token) { [weak self] err in
            guard let self else { return }
            self.isApplying = false
            self.applyButton.isEnabled = true
            guard self.applyGen == gen, self.isViewLoaded, self.view.window != nil else { return }
            if let err {
                self.setError(err)
            } else {
                self.setError(nil)
                self.onDismiss()
            }
        }
    }
}

// MARK: - Tailscale Share Card

@MainActor
final class TailscaleShareCard {
    let view = NSView()
    var onCopyLink: (() -> Void)? {
        get { copyButton.onClick }
        set { copyButton.onClick = newValue }
    }
    var onCopyErrorForAI: (() -> Void)? {
        get { aiCopyButton.onClick }
        set { aiCopyButton.onClick = newValue }
    }

    private let deviceNameLabel = HubTheme.makeLabel("", size: 15, weight: .semibold)
    private let subtitleLabel = InlineLinkLabel(size: 12.5)
    private let tailscaleActionButton = ModernButton(variant: .secondary, compact: true)
    private let aiCopyButton = ModernButton(variant: .secondary, compact: true, title: AppLanguage.shared.t("ai.copy"))
    private let copyButton = ModernButton(variant: .primary, compact: false)
    private var qrBadge = QRCodeBadge()

    init() {
        let iconBadge = IconBadge(
            size: 40,
            cornerRadius: 11,
            symbol: HostController.localDeviceType == "desktop" ? "desktopcomputer" : "laptopcomputer",
            symbolSize: 18,
            symbolWeight: .medium,
            tone: .accent
        )
        view.translatesAutoresizingMaskIntoConstraints = false
        deviceNameLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)

        let titleStack = HubTheme.makeStack([deviceNameLabel, subtitleLabel], orientation: .vertical, alignment: .leading, spacing: 2)
        let headerRow = HubTheme.makeStack([iconBadge.view, titleStack], orientation: .horizontal, alignment: .centerY, spacing: 12)

        aiCopyButton.isHidden = true

        let leftStack = HubTheme.makeStack([headerRow, tailscaleActionButton, aiCopyButton, copyButton], orientation: .vertical, alignment: .leading, spacing: 12)
        let spacer = HubTheme.makeSpacer(minWidth: 8, priority: .init(1))
        let mainRow = HubTheme.makeStack([leftStack, spacer, qrBadge.view], orientation: .horizontal, alignment: .centerY, spacing: 14)
        view.addSubview(mainRow)
        mainRow.pinEdges(to: view)
    }

    func update(state: HubState, lang: AppLanguage) {
        let httpsRequired = state.networkError?.contains("login.tailscale.com/admin/dns") == true
        let notInstalled = state.networkError == TSAccess.AccessError.notInstalled.errorDescription
        let showAI = state.networkError.map { !AITroubleshoot.isSimpleTailscalePrerequisite($0) } ?? false

        deviceNameLabel.stringValue = state.deviceName
        if let error = state.networkError {
            let tunRequired = error == TSAccess.AccessError.tunRequired.errorDescription
            if notInstalled, let downloadURL = URL(string: "https://tailscale.com/download/mac") {
                subtitleLabel.setInlineLink(
                    prefix: lang.t("tailscale.notInstalled"),
                    prefixColor: .systemOrange,
                    linkText: lang.t("tailscale.getTailscale"),
                    url: downloadURL
                )
            } else if httpsRequired {
                subtitleLabel.setPlainText(lang.t("tailscale.httpsRequired"), color: .systemOrange)
            } else {
                let text = tunRequired ? lang.t("tailscale.tunRequired") : (showAI ? lang.t("ai.tailscaleFailed") : error)
                subtitleLabel.setPlainText(text, color: .systemOrange)
            }
        } else if state.remoteURL != nil {
            subtitleLabel.setPlainText(lang.t("share.scanOrCopy"), color: .secondaryLabelColor)
        } else {
            subtitleLabel.setPlainText(lang.t("share.connecting"), color: .secondaryLabelColor)
        }

        tailscaleActionButton.isHidden = !httpsRequired
        if httpsRequired {
            tailscaleActionButton.configure(title: lang.t("tailscale.openConsole"), leadingSymbol: "arrow.up.right")
            tailscaleActionButton.onClick = {
                if let url = URL(string: "https://login.tailscale.com/admin/dns") {
                    NSWorkspace.shared.open(url)
                }
            }
        }

        aiCopyButton.isHidden = !showAI
        if showAI {
            configureAICopyButton(aiCopyButton, copied: state.aiCopiedTarget == .tailscale, lang: lang)
        }

        let hasURL = state.remoteURL != nil
        copyButton.isHidden = !hasURL
        if hasURL {
            configureShareCopyButton(copyButton, copied: state.copied, lang: lang)
        }
        qrBadge.update(url: state.remoteURL)
    }
}

// MARK: - Direct Share Card

@MainActor
final class DirectShareCard: NSObject {
    let view = NSView()
    var onToggleEnabled: ((Bool) -> Void)?
    var onSelectAddress: ((String) -> Void)?
    var onCopyLink: (() -> Void)?
    var onRotateToken: (() -> Void)?
    var onSetTokenPinned: ((Bool) -> Void)?
    var onSetTOTPEnabled: ((Bool) -> Void)?
    var onCopyCode: (() -> Void)?
    var onSetToken: ((String, @escaping @MainActor (String?) -> Void) -> Void)?
    var onSetPort: ((UInt16, @escaping @MainActor (String?) -> Void) -> Void)?
    var onCopyErrorForAI: (() -> Void)? {
        get { aiCopyButton.onClick }
        set { aiCopyButton.onClick = newValue }
    }

    private let iconBadge = IconBadge(
        size: 40,
        cornerRadius: 11,
        symbol: "network",
        symbolSize: 18,
        symbolWeight: .medium,
        tone: .accent
    )
    private let titleLabel = HubTheme.makeLabel("", size: 15, weight: .semibold)
    let portPill = HubActionControl()
    private let portLabel = HubTheme.makeLabel("", size: 11, weight: .medium, monospaced: true, color: .secondaryLabelColor)
    private let subtitleLabel = HubTheme.makeLabel("", size: 12.5, color: .secondaryLabelColor)
    private let enableSwitch = NSSwitch()

    private let expandedStack = HubTheme.makeStack(orientation: .vertical, alignment: .width, spacing: 16)
    private let noInterfaceLabel = HubTheme.makeLabel("", size: 12, color: .secondaryLabelColor)
    private let interfacePicker = HubActionControl()
    private let interfaceLabel = HubTheme.makeLabel("", size: 12.5, weight: .medium, monospaced: true)
    private let interfaceChevron = HubTheme.makeSymbolView("chevron.up.down", size: 10, weight: .semibold, tint: .secondaryLabelColor)
    let tokenPill = HubActionControl()
    private let tokenCaptionLabel = HubTheme.makeLabel("", size: 11, weight: .medium, color: .secondaryLabelColor)
    private let tokenValueLabel = HubTheme.makeLabel("", size: 11, weight: .medium, monospaced: true, color: .secondaryLabelColor)
    private let copyButton = ModernButton(variant: .primary, compact: false)
    private let pinButton = ModernButton(variant: .secondary, compact: false, leadingSymbol: "pin")
    private let rotateButton = ModernButton(variant: .icon, compact: false, leadingSymbol: "arrow.clockwise")
    let codePill = HubActionControl()
    private let codeCaptionLabel = HubTheme.makeLabel("", size: 11, weight: .medium, color: .secondaryLabelColor)
    private let codeTimerLabel = HubTheme.makeLabel("", size: 11, weight: .medium, monospaced: true, color: .secondaryLabelColor)
    private let totpCaptionLabel = HubTheme.makeLabel("", size: 12.5, color: .secondaryLabelColor)
    private let totpSwitch = NSSwitch()
    private let aiCopyButton = ModernButton(variant: .secondary, compact: true, title: AppLanguage.shared.t("ai.copy"))
    private let aiRow = HubTheme.makeStack(orientation: .horizontal, alignment: .centerY, spacing: 8)
    private var qrBadge = QRCodeBadge()

    // The window is a fixed 500 pt wide and the QR badge sits next to the controls, so the token
    // row needs a hard floor: the token and the code pill must never be squeezed away. The floor is
    // measured from the labels (see refreshTokenRowWidth) but never allowed past the room the card
    // actually has left.
    static let rotateButtonWidth: CGFloat = 30
    static let tokenRowSpacing: CGFloat = 6
    static let tokenPillMinWidth: CGFloat = 88
    static let codePillMinWidth: CGFloat = 92
    static let tokenRowMaxFloor: CGFloat = 286
    // The enrollment payload is denser than a one-click link, but the badge stays the same size in
    // both modes: resizing it when two-step verification flips would shift every control in the card.
    static let qrBadgeSize: CGFloat = 128

    private var currentInterfaces: [DirectNetworkInterface] = []
    private var selectedInterfaceAddress: String?
    private var currentPort: UInt16 = DirectNetworkConfig.defaultPort
    private var currentToken: String = ""
    private var currentTokenPinned = false
    private var currentTOTPEnabled = true
    private var codeCopiedAt: Date?
    private var portPopover: NSPopover?
    private var tokenPopover: NSPopover?
    private var tokenRowWidthFloor: NSLayoutConstraint?
    private var codeCaptionAllowance: CGFloat = 0

    override init() {
        super.init()
        view.translatesAutoresizingMaskIntoConstraints = false

        portPill.wantsLayer = true
        portPill.translatesAutoresizingMaskIntoConstraints = false
        portPill.isPill = true
        portPill.tracksHover = true
        portPill.customAccessibilityLabel = AppLanguage.shared.t("direct.portTitle")
        portLabel.setContentCompressionResistancePriority(.required, for: .horizontal)
        portPill.addSubview(portLabel)
        portLabel.pinEdges(to: portPill, horizontal: 7, vertical: 2)
        portPill.hoverLabel = portLabel
        portPill.hoverFill = (.labelColor, 0.06, 0.11)
        portPill.onClick = { [weak self] in self?.togglePortPopover() }

        let titleRow = HubTheme.makeStack([titleLabel, portPill], orientation: .horizontal, alignment: .centerY, spacing: 6)
        subtitleLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)

        let headerTextStack = HubTheme.makeStack([titleRow, subtitleLabel], orientation: .vertical, alignment: .leading, spacing: 2)

        enableSwitch.controlSize = .small
        enableSwitch.translatesAutoresizingMaskIntoConstraints = false
        enableSwitch.target = self
        enableSwitch.action = #selector(switchToggled(_:))

        let topRow = HubTheme.makeStack([iconBadge.view, headerTextStack, HubTheme.makeSpacer(minWidth: 8), enableSwitch], orientation: .horizontal, alignment: .centerY, spacing: 12)

        interfacePicker.wantsLayer = true
        interfacePicker.translatesAutoresizingMaskIntoConstraints = false
        interfacePicker.tracksHover = true
        interfacePicker.customAccessibilityRole = .popUpButton
        interfacePicker.layer?.cornerRadius = 8
        interfacePicker.layer?.cornerCurve = .continuous
        interfacePicker.layer?.borderWidth = 1
        interfacePicker.focusRingCornerRadius = 8
        interfaceLabel.font = NSFont.monospacedDigitSystemFont(ofSize: 12.5, weight: .medium)
        interfaceLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        interfaceChevron.setContentHuggingPriority(.required, for: .horizontal)
        let pickerStack = HubTheme.makeStack(
            [interfaceLabel, HubTheme.makeSpacer(minWidth: 8, priority: .init(1)), interfaceChevron],
            orientation: .horizontal,
            alignment: .centerY,
            spacing: 6
        )
        interfacePicker.addSubview(pickerStack)
        pickerStack.pinEdges(to: interfacePicker, horizontal: 10, vertical: 0)
        interfacePicker.heightAnchor.constraint(equalToConstant: 34).isActive = true
        interfacePicker.widthAnchor.constraint(lessThanOrEqualToConstant: 230).isActive = true
        interfacePicker.onAppearance = { ctrl, dark, hovering in
            guard let layer = ctrl.layer else { return }
            if dark {
                layer.backgroundColor = NSColor.white.withAlphaComponent(hovering ? 0.11 : 0.07).cgColor
                layer.borderColor = NSColor.white.withAlphaComponent(hovering ? 0.22 : 0.14).cgColor
            } else {
                let base = NSColor.controlBackgroundColor
                let bg = hovering ? (base.blended(withFraction: 0.05, of: .labelColor) ?? base) : base
                layer.backgroundColor = bg.cgColor
                layer.borderColor = NSColor.labelColor.withAlphaComponent(hovering ? 0.18 : 0.11).cgColor
            }
            layer.shadowColor = NSColor.black.withAlphaComponent(0.04).cgColor
            layer.shadowRadius = 2
            layer.shadowOffset = CGSize(width: 0, height: -1)
            layer.shadowOpacity = 1
        }
        interfacePicker.onClick = { [weak self] in self?.showInterfaceMenu() }

        tokenPill.wantsLayer = true
        tokenPill.translatesAutoresizingMaskIntoConstraints = false
        tokenPill.isPill = true
        tokenPill.tracksHover = true
        tokenPill.customAccessibilityLabel = AppLanguage.shared.t("direct.tokenTitle")
        tokenCaptionLabel.setContentCompressionResistancePriority(.required, for: .horizontal)
        tokenValueLabel.lineBreakMode = .byTruncatingMiddle
        tokenValueLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let tokenStack = HubTheme.makeStack([tokenCaptionLabel, tokenValueLabel], orientation: .horizontal, alignment: .centerY, spacing: 5)
        tokenPill.addSubview(tokenStack)
        tokenStack.pinEdges(to: tokenPill, horizontal: 6, vertical: 2)
        tokenPill.hoverLabel = tokenValueLabel
        tokenPill.hoverFill = (.labelColor, 0.06, 0.11)
        tokenPill.widthAnchor.constraint(lessThanOrEqualToConstant: 232).isActive = true
        tokenPill.widthAnchor.constraint(greaterThanOrEqualToConstant: DirectShareCard.tokenPillMinWidth).isActive = true
        tokenPill.onClick = { [weak self] in self?.toggleTokenPopover() }

        copyButton.onClick = { [weak self] in self?.onCopyLink?() }
        copyButton.setContentHuggingPriority(.defaultLow, for: .horizontal)
        pinButton.onClick = { [weak self] in self?.onSetTokenPinned?(!(self?.currentTokenPinned ?? false)) }
        rotateButton.customAccessibilityLabel = AppLanguage.shared.t("direct.rotateHelp")
        rotateButton.setContentHuggingPriority(.required, for: .horizontal)
        rotateButton.setStableWidth(forTitles: [], minWidth: DirectShareCard.rotateButtonWidth)
        rotateButton.onClick = { [weak self] in self?.onRotateToken?() }

        let tokenRow = HubTheme.makeStack(
            [tokenPill, rotateButton, codePill, HubTheme.makeSpacer(priority: .init(1))],
            orientation: .horizontal,
            alignment: .centerY,
            spacing: DirectShareCard.tokenRowSpacing
        )
        let rowFloor = tokenRow.widthAnchor.constraint(greaterThanOrEqualToConstant: 200)
        rowFloor.isActive = true
        tokenRowWidthFloor = rowFloor
        let buttonRow = HubTheme.makeStack([copyButton, pinButton], orientation: .horizontal, alignment: .centerY, spacing: 8)

        codePill.wantsLayer = true
        codePill.translatesAutoresizingMaskIntoConstraints = false
        codePill.isPill = true
        codePill.tracksHover = true
        codePill.customAccessibilityLabel = AppLanguage.shared.t("direct.codeTitle")
        codeCaptionLabel.setContentCompressionResistancePriority(.defaultHigh, for: .horizontal)
        codeTimerLabel.setContentCompressionResistancePriority(.defaultHigh, for: .horizontal)
        let codeStack = HubTheme.makeStack(
            [codeCaptionLabel, codeTimerLabel],
            orientation: .horizontal,
            alignment: .centerY,
            spacing: 5
        )
        codePill.addSubview(codeStack)
        codeStack.pinEdges(to: codePill, horizontal: 6, vertical: 5)
        codePill.hoverLabel = codeCaptionLabel
        codePill.hoverFill = (.labelColor, 0.06, 0.11)
        codePill.widthAnchor.constraint(greaterThanOrEqualToConstant: DirectShareCard.codePillMinWidth).isActive = true
        codePill.onClick = { [weak self] in
            guard let self else { return }
            self.codeCopiedAt = Date()
            self.onCopyCode?()
        }

        totpSwitch.controlSize = .small
        totpSwitch.translatesAutoresizingMaskIntoConstraints = false
        totpSwitch.target = self
        totpSwitch.action = #selector(totpSwitchToggled(_:))
        totpCaptionLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let totpRow = HubTheme.makeStack(
            [totpCaptionLabel, HubTheme.makeSpacer(minWidth: 8, priority: .init(1)), totpSwitch],
            orientation: .horizontal,
            alignment: .centerY,
            spacing: 8
        )

        let leftControls = HubTheme.makeStack(
            [noInterfaceLabel, interfacePicker, tokenRow, buttonRow, totpRow],
            orientation: .vertical,
            alignment: .width,
            spacing: 12
        )
        leftControls.setContentHuggingPriority(.defaultHigh, for: .horizontal)
        let bodyRow = HubTheme.makeStack([leftControls, HubTheme.makeSpacer(minWidth: 4, priority: .init(1)), qrBadge.view], orientation: .horizontal, alignment: .centerY, spacing: 14)

        expandedStack.addArrangedSubview(HubTheme.makeDivider(alpha: 0.45))
        expandedStack.addArrangedSubview(bodyRow)

        aiRow.addArrangedSubview(aiCopyButton)
        aiRow.addArrangedSubview(HubTheme.makeSpacer(priority: .init(1)))
        aiRow.isHidden = true

        let rootStack = HubTheme.makeStack([topRow, aiRow, expandedStack], orientation: .vertical, alignment: .width, spacing: 12)
        view.addSubview(rootStack)
        rootStack.pinEdges(to: view)
    }

    func update(state: HubState, lang: AppLanguage) {
        titleLabel.stringValue = lang.t("direct.title")
        currentPort = state.directPort
        currentToken = state.directToken
        currentTokenPinned = state.directTokenPinned
        portLabel.stringValue = ":\(state.directPort)"
        portPill.customAccessibilityLabel = "\(lang.t("direct.portTitle")) :\(state.directPort)"
        portPill.toolTip = lang.t("direct.portTooltip")
        iconBadge.configure(symbol: "network", tone: state.directEnabled ? .accent : .muted)

        if state.directError != nil {
            subtitleLabel.stringValue = lang.t("ai.directFailed")
            subtitleLabel.textColor = .systemOrange
            aiRow.isHidden = false
            configureAICopyButton(aiCopyButton, copied: state.aiCopiedTarget == .direct, lang: lang)
        } else {
            aiRow.isHidden = true
            if state.directEnabled {
                subtitleLabel.stringValue = lang.t("direct.active")
                subtitleLabel.textColor = .secondaryLabelColor
            } else {
                subtitleLabel.stringValue = lang.t("direct.inactive")
                subtitleLabel.textColor = .secondaryLabelColor
            }
        }

        enableSwitch.state = state.directEnabled ? .on : .off
        expandedStack.isHidden = !state.directEnabled

        if !state.directEnabled {
            return
        }

        currentInterfaces = state.directInterfaces
        if state.directInterfaces.isEmpty {
            noInterfaceLabel.stringValue = lang.t("direct.noInterface")
            noInterfaceLabel.isHidden = false
            interfacePicker.isHidden = true
            selectedInterfaceAddress = nil
        } else {
            noInterfaceLabel.isHidden = true
            interfacePicker.isHidden = false
            let selected = state.directInterfaces.first(where: { $0.address == state.selectedDirectAddress })
                ?? state.directInterfaces[0]
            selectedInterfaceAddress = selected.address
            interfaceLabel.stringValue = selected.label
            interfacePicker.customAccessibilityLabel = selected.label
            interfaceChevron.isHidden = state.directInterfaces.count <= 1
        }

        let shareURL = state.directShareURL
        codeCaptionAllowance = max(
            Self.textWidth(lang.t("direct.codeTitle"), font: codeCaptionLabel.font ?? .systemFont(ofSize: 11, weight: .medium)),
            Self.textWidth(lang.t("share.copied"), font: codeCaptionLabel.font ?? .systemFont(ofSize: 11, weight: .medium))
        )
        let totpOn = state.directTOTPEnabled
        currentTOTPEnabled = totpOn

        totpCaptionLabel.stringValue = lang.t("direct.totpTitle")
        totpSwitch.state = totpOn ? .on : .off
        let totpHelp = lang.t("direct.totpHelp")
        totpSwitch.toolTip = totpHelp
        totpSwitch.setAccessibilityLabel(totpHelp)

        codePill.isHidden = !totpOn
        if totpOn {
            let justCopied = codeCopiedAt.map { Date().timeIntervalSince($0) < 1.6 } ?? false
            codeCaptionLabel.stringValue = justCopied ? lang.t("share.copied") : lang.t("direct.codeTitle")
            codeTimerLabel.stringValue = String(format: "\u{21BB} %02ds", max(0, min(99, state.directTOTPSecondsLeft)))
            let codeHelp = lang.t("direct.codeHelp", ["period": String(TOTP.period)]) + " " + lang.t("direct.codeCopyHelp")
            codePill.toolTip = codeHelp
            codePill.customAccessibilityLabel = codeHelp
            codePill.customAccessibilityValue = nil
            codePill.isEnabled = !state.directTOTPCode.isEmpty
            let addressTitle = lang.t("direct.copyAddress")
            configureCopyButton(copyButton, copied: state.directCopied, lang: lang, title: addressTitle, leadingSymbol: "link")
            copyButton.isEnabled = (shareURL != nil)
            copyButton.toolTip = shareURL ?? addressTitle
            copyButton.customAccessibilityLabel = addressTitle
            qrBadge.view.toolTip = lang.t("direct.scanHelp")
        } else {
            configureShareCopyButton(copyButton, copied: state.directCopied, lang: lang)
            copyButton.isEnabled = (shareURL != nil)
        }

        let tokenText = state.directToken.isEmpty ? lang.t("direct.tokenNone") : state.directToken
        tokenCaptionLabel.stringValue = lang.t("direct.tokenTitle")
        tokenValueLabel.stringValue = tokenText
        tokenValueLabel.textColor = state.directToken.isEmpty ? .tertiaryLabelColor : .secondaryLabelColor
        let tokenHelp = lang.t("direct.tokenTooltip")
        tokenPill.toolTip = tokenHelp
        tokenPill.customAccessibilityLabel = "\(lang.t("direct.tokenTitle")) \(tokenText)"
        tokenPill.customAccessibilityValue = tokenText

        pinButton.variant = state.directTokenPinned ? .success : .secondary
        pinButton.configure(
            title: lang.t(state.directTokenPinned ? "direct.pinned" : "direct.pin"),
            leadingSymbol: state.directTokenPinned ? "pin.fill" : "pin"
        )
        let pinHelp = lang.t(state.directTokenPinned ? "direct.pinHelpOn" : "direct.pinHelpOff")
        pinButton.toolTip = pinHelp
        pinButton.customAccessibilityLabel = pinHelp
        pinButton.customAccessibilityValue = state.directTokenPinned

        let rotateHelp = lang.t(state.directTokenPinned ? "direct.rotateHelpPinned" : "direct.rotateHelp")
        rotateButton.toolTip = rotateHelp
        rotateButton.customAccessibilityLabel = rotateHelp
        rotateButton.isEnabled = !state.directTokenPinned
        qrBadge.setPreferredSize(DirectShareCard.qrBadgeSize)
        qrBadge.update(url: state.directQRURL)
        refreshTokenRowWidth()
    }

    // The token row lives next to the QR badge inside a fixed-width window, so its floor is measured
    // from the labels that are actually on screen instead of hard-coded per language.
    private func refreshTokenRowWidth() {
        let tokenText = ceil(tokenCaptionLabel.intrinsicContentSize.width)
            + min(ceil(tokenValueLabel.intrinsicContentSize.width), 170)
            + 17
        let tokenPillWidth = min(232, max(DirectShareCard.tokenPillMinWidth, tokenText))
        // The code pill only shows with two-step verification on, but its room is reserved in both
        // modes: this row sets the width of the picker and the button rows above and below it, so
        // flipping the 2FA switch must not move anything. The caption allowance covers the copied
        // confirmation too, otherwise copying the code would widen the row for 1.6 s.
        let codeText = max(codeCaptionAllowance, ceil(codeCaptionLabel.intrinsicContentSize.width))
            + ceil(codeTimerLabel.intrinsicContentSize.width)
            + 22
        let codePillWidth = max(DirectShareCard.codePillMinWidth, codeText)
        let needed = tokenPillWidth
            + DirectShareCard.rotateButtonWidth
            + codePillWidth
            + DirectShareCard.tokenRowSpacing * 2
            + 6
        tokenRowWidthFloor?.constant = min(DirectShareCard.tokenRowMaxFloor, max(200, needed))
    }

    private static func textWidth(_ string: String, font: NSFont) -> CGFloat {
        ceil((string as NSString).size(withAttributes: [.font: font]).width)
    }

    @objc private func switchToggled(_ sender: NSSwitch) {
        onToggleEnabled?(sender.state == .on)
    }

    @objc private func totpSwitchToggled(_ sender: NSSwitch) {
        onSetTOTPEnabled?(sender.state == .on)
    }

    private func showInterfaceMenu() {
        guard !currentInterfaces.isEmpty else { return }
        let menu = NSMenu()
        for iface in currentInterfaces {
            let item = NSMenuItem(title: iface.label, action: #selector(interfaceSelected(_:)), keyEquivalent: "")
            item.target = self
            item.representedObject = iface.address
            item.state = (iface.address == selectedInterfaceAddress) ? .on : .off
            menu.addItem(item)
        }
        menu.popUp(positioning: nil, at: NSPoint(x: 0, y: interfacePicker.bounds.maxY + 4), in: interfacePicker)
    }

    @objc private func interfaceSelected(_ sender: NSMenuItem) {
        guard let address = sender.representedObject as? String else { return }
        onSelectAddress?(address)
    }

    func togglePortPopover() {
        if let popover = portPopover, popover.isShown {
            popover.close()
            return
        }
        let popover = NSPopover()
        popover.behavior = .transient
        popover.contentViewController = PortEditorViewController(
            initialPort: currentPort,
            onApplyPort: { [weak self] port, done in
                guard let self, let handler = self.onSetPort else { done(nil); return }
                handler(port, done)
            },
            onDismiss: { [weak popover] in popover?.close() }
        )
        popover.show(relativeTo: portPill.bounds, of: portPill, preferredEdge: .maxY)
        portPopover = popover
    }

    func closePortPopover() {
        portPopover?.close()
    }

    func toggleTokenPopover() {
        if let popover = tokenPopover, popover.isShown {
            popover.close()
            return
        }
        let popover = NSPopover()
        popover.behavior = .transient
        popover.contentViewController = TokenEditorViewController(
            initialToken: currentToken,
            onApplyToken: { [weak self] token, done in
                guard let self, let handler = self.onSetToken else { done(nil); return }
                handler(token, done)
            },
            onDismiss: { [weak popover] in popover?.close() }
        )
        popover.show(relativeTo: tokenPill.bounds, of: tokenPill, preferredEdge: .maxY)
        tokenPopover = popover
    }

    func closeTokenPopover() {
        tokenPopover?.close()
    }
}
