import CryptoKit
import Foundation
#if canImport(SystemConfiguration)
import SystemConfiguration
#endif

/// Time-based one-time passwords for Direct Network (LAN / VPN) sign-in.
///
/// The Direct Network access token is the *seed*: it is encoded as a RFC 4648 Base32 secret and
/// fed into RFC 6238 (HMAC-SHA1, 6 digits, 30 s period). Viewers scan the generated
/// `otpauth://` QR code with an authenticator app and sign in with the rolling 6-digit code, so
/// the long-lived token itself never travels over the network.
enum TOTP {
    static let issuer = "tailRemote"
    static let digits = 6
    static let period = 30
    static let algorithm = "SHA1"

    /// Accepts the current step plus this many neighbours, which covers clock skew and the
    /// viewer typing a code that was about to roll over.
    static let acceptedWindowSteps = 1

    private static let base32Alphabet = Array("ABCDEFGHIJKLMNOPQRSTUVWXYZ234567".utf8)

    // MARK: - Secret derivation

    /// RFC 4648 Base32 (no padding) of the token bytes, i.e. the `secret=` part of the QR payload.
    static func base32Encode(_ bytes: [UInt8]) -> String {
        guard !bytes.isEmpty else { return "" }
        var out = [UInt8]()
        out.reserveCapacity((bytes.count * 8 + 4) / 5)
        var buffer: UInt32 = 0
        var bits = 0
        for byte in bytes {
            buffer = (buffer << 8) | UInt32(byte)
            bits += 8
            while bits >= 5 {
                bits -= 5
                out.append(base32Alphabet[Int((buffer >> UInt32(bits)) & 0x1F)])
            }
        }
        if bits > 0 {
            out.append(base32Alphabet[Int((buffer << UInt32(5 - bits)) & 0x1F)])
        }
        return String(decoding: out, as: UTF8.self)
    }

    /// Tolerant decoder: ignores spaces, hyphens and `=` padding, accepts lower case.
    static func base32Decode(_ raw: String) -> [UInt8]? {
        var buffer: UInt32 = 0
        var bits = 0
        var out = [UInt8]()
        out.reserveCapacity(raw.utf8.count * 5 / 8)
        for raw8 in raw.utf8 {
            var value: Int?
            switch raw8 {
            case 0x61...0x7A: value = Int(raw8 - 0x61)          // a-z
            case 0x41...0x5A: value = Int(raw8 - 0x41)          // A-Z
            case 0x32...0x37: value = Int(raw8 - 0x32) + 26     // 2-7
            case 0x20, 0x09, 0x0A, 0x0D, 0x2D, 0x3D: continue   // separators / padding
            default: return nil
            }
            buffer = (buffer << 5) | UInt32(value!)
            bits += 5
            if bits >= 8 {
                bits -= 8
                out.append(UInt8((buffer >> UInt32(bits)) & 0xFF))
            }
        }
        return out
    }

    /// Base32 secret for a Direct Network token. Empty tokens have no secret.
    static func secret(forToken token: String) -> String {
        guard !token.isEmpty else { return "" }
        return base32Encode(Array(token.utf8))
    }

    // MARK: - Codes

    /// RFC 6238 code for an already-Base32 secret at an absolute time.
    static func code(secret: String, at time: Date = Date(), digits: Int = TOTP.digits, period: Int = TOTP.period) -> String? {
        guard let key = base32Decode(secret), !key.isEmpty, period > 0, digits > 0 else { return nil }
        let counter = Int64(floor(time.timeIntervalSince1970 / Double(period)))
        var counterBytes = [UInt8](repeating: 0, count: 8)
        var value = UInt64(bitPattern: counter)
        for i in stride(from: 7, through: 0, by: -1) {
            counterBytes[i] = UInt8(value & 0xFF)
            value >>= 8
        }
        let mac = HMAC<Insecure.SHA1>.authenticationCode(for: Data(counterBytes), using: SymmetricKey(data: key))
        let digest = [UInt8](mac)
        guard digest.count >= 4 else { return nil }
        let offset = Int(digest[digest.count - 1] & 0x0F)
        guard offset + 3 < digest.count else { return nil }
        var truncated = UInt32(digest[offset] & 0x7F) << 24
        truncated |= UInt32(digest[offset + 1]) << 16
        truncated |= UInt32(digest[offset + 2]) << 8
        truncated |= UInt32(digest[offset + 3])
        var modulus: UInt32 = 1
        for _ in 0..<digits { modulus *= 10 }
        return String(format: "%0\(digits)u", truncated % modulus)
    }

    static func currentCode(token: String, at time: Date = Date()) -> String? {
        let secret = secret(forToken: token)
        guard !secret.isEmpty else { return nil }
        return code(secret: secret, at: time)
    }

    /// Constant-time check of a typed passcode against the rolling code for `token`.
    static func matches(_ candidate: String, token: String, at time: Date = Date(), window: Int = acceptedWindowSteps) -> Bool {
        guard let secret = optionalSecret(forToken: token) else { return false }
        guard let typed = DirectNetworkConfig.normalizeTOTPInput(candidate) else { return false }
        for step in -window...window {
            let at = time.addingTimeInterval(TimeInterval(step * period))
            guard let expected = code(secret: secret, at: at) else { return false }
            if DirectNetworkConfig.constantTimeEqual(typed, expected) { return true }
        }
        return false
    }

    /// Seconds left before the displayed code rolls over (used for the countdown in the Hub).
    static func secondsRemaining(at time: Date = Date(), period: Int = TOTP.period) -> Int {
        guard period > 0 else { return 0 }
        let seconds = Int(time.timeIntervalSince1970)
        let remainder = seconds % period
        return remainder == 0 ? period : period - remainder
    }

    private static func optionalSecret(forToken token: String) -> String? {
        let secret = secret(forToken: token)
        return secret.isEmpty ? nil : secret
    }

    // MARK: - QR payload

    /// `otpauth://totp/<host>?secret=<base32 token>&issuer=tailRemote&algorithm=SHA1&digits=6&period=30`
    static func otpauthURL(token: String, label: String? = nil, period: Int = TOTP.period) -> String? {
        guard let secret = optionalSecret(forToken: token) else { return nil }
        let name = label ?? localHostName()
        guard let encodedName = name.addingPercentEncoding(withAllowedCharacters: otpauthLabelAllowed) else { return nil }
        return "otpauth://totp/\(encodedName)?secret=\(secret)&issuer=\(issuer)&algorithm=\(algorithm)&digits=\(digits)&period=\(period)"
    }

    private static let otpauthLabelAllowed: CharacterSet = {
        var set = CharacterSet(charactersIn: "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~")
        set.formUnion(CharacterSet(charactersIn: "!$&'()*+,;=:@"))
        return set
    }()

    /// The account label shown by authenticator apps: the macOS LocalHostName (`lfqiudeMac-mini`).
    /// Cached because the QR payload is rebuilt on every status refresh and the name rarely changes.
    static let cachedLabel: String = normalizedLocalHostName()

    static func localHostName() -> String { cachedLabel }

    private static func normalizedLocalHostName() -> String {
        #if canImport(SystemConfiguration)
        if let stored = SCDynamicStoreCopyLocalHostName(nil) {
            let name = (stored as String).trimmingCharacters(in: .whitespacesAndNewlines)
            if !name.isEmpty { return name }
        }
        #endif
        let fallback = ProcessInfo.processInfo.hostName
        let raw = Host.current().localizedName ?? fallback
        var name = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if name.hasSuffix(".local") { name = String(name.dropLast(".local".count)) }
        name = name.replacingOccurrences(of: " ", with: "_")
        return name.isEmpty ? fallback : name
    }
}
