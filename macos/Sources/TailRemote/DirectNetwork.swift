import Darwin
import Foundation
import Security

struct DirectNetworkConfig: Equatable, Sendable {
    static let defaultPort: UInt16 = 8444

    static func isValidPort(_ port: Int) -> Bool {
        (1024...65535).contains(port) && port != Int(TSAccess.localPort) && port != TSAccess.remotePort
    }

    static func isValidPort(_ port: UInt16) -> Bool {
        isValidPort(Int(port))
    }

    var enabled: Bool = false
    var port: UInt16 = defaultPort
    var token: String = ""
    /// When true the access token is fixed: it survives Direct Network on/off toggles
    /// and is never replaced by an automatic or requested rotation.
    var tokenPinned: Bool = false
    /// When true (the default) viewers sign in with a rolling 6-digit TOTP code derived from the
    /// access token. The token then acts as the seed only and is never a usable passcode itself.
    var totpEnabled: Bool = true

    var dictionary: [String: Any] {
        [
            "enabled": enabled,
            "port": Int(port),
            "token": token,
            "tokenPinned": tokenPinned,
            "totpEnabled": totpEnabled,
        ]
    }

    init(
        enabled: Bool = false,
        port: UInt16 = defaultPort,
        token: String = "",
        tokenPinned: Bool = false,
        totpEnabled: Bool = true
    ) {
        self.enabled = enabled
        self.port = port
        self.token = token
        self.tokenPinned = tokenPinned
        self.totpEnabled = totpEnabled
    }

    init?(dictionary dict: [String: Any]) {
        guard let enabled = JSONObject.bool(dict, "enabled"),
              let port = JSONObject.int(dict, "port"), (0...65535).contains(port),
              let token = dict["token"] as? String else { return nil }
        self.enabled = enabled
        self.port = UInt16(port)
        self.token = token
        self.tokenPinned = JSONObject.bool(dict, "tokenPinned") ?? false
        // Older settings files have no key; TOTP stays on so an upgrade never weakens sign-in.
        self.totpEnabled = JSONObject.bool(dict, "totpEnabled") ?? true
    }

    private static let crockfordAlphabet = Array("0123456789ABCDEFGHJKMNPQRSTVWXYZ".utf8)
    static let shortTokenLength = 6

    static func generateToken() -> String {
        var bytes = [UInt8](repeating: 0, count: shortTokenLength)
        _ = SecRandomCopyBytes(kSecRandomDefault, bytes.count, &bytes)
        var chars = [UInt8]()
        chars.reserveCapacity(shortTokenLength)
        for b in bytes {
            chars.append(crockfordAlphabet[Int(b & 31)])
        }
        return String(decoding: chars, as: UTF8.self)
    }

    static func isShortToken(_ token: String) -> Bool {
        let bytes = Array(token.utf8)
        guard bytes.count == shortTokenLength else { return false }
        for b in bytes {
            if !crockfordAlphabet.contains(b) { return false }
        }
        return true
    }

    static func normalizeShortCandidate(_ candidate: String) -> String {
        var out = [UInt8]()
        out.reserveCapacity(candidate.utf8.count)
        for raw in candidate.utf8 {
            if raw == 0x20 || raw == 0x09 || raw == 0x0A || raw == 0x0D || raw == 0x2D {
                continue
            }
            var c = raw
            if c >= 0x61 && c <= 0x7A { c -= 32 }
            if c == 0x4F { c = 0x30 } // O -> 0
            else if c == 0x49 || c == 0x4C { c = 0x31 } // I, L -> 1
            out.append(c)
        }
        return String(decoding: out, as: UTF8.self)
    }

    static func tokenMatches(_ candidate: String, expected: String) -> Bool {
        if isShortToken(expected) {
            return constantTimeEqual(normalizeShortCandidate(candidate), expected)
        }
        if constantTimeEqual(candidate, expected) { return true }
        // Manually chosen tokens are always uppercase, so let viewers type them the way they
        // would type a generated code: any letter case, with spaces or separators ignored.
        guard isValidManualToken(expected), let typed = normalizeManualToken(candidate) else {
            return false
        }
        return constantTimeEqual(typed, expected)
    }

    // MARK: Manual (user-chosen) access tokens

    static let manualTokenMinLength = 6
    static let manualTokenMaxLength = 32

    /// Uppercases a typed token and drops separators; nil when it contains unsupported characters.
    static func normalizeManualToken(_ candidate: String) -> String? {
        var out = [UInt8]()
        out.reserveCapacity(candidate.utf8.count)
        for raw in candidate.utf8 {
            if raw == 0x20 || raw == 0x09 || raw == 0x0A || raw == 0x0D || raw == 0x2D || raw == 0x5F {
                continue
            }
            var c = raw
            if c >= 0x61 && c <= 0x7A { c -= 32 }
            guard (c >= 0x30 && c <= 0x39) || (c >= 0x41 && c <= 0x5A) else { return nil }
            out.append(c)
        }
        return String(decoding: out, as: UTF8.self)
    }

    /// Manual tokens are typed by hand on the viewer side, so they stay short enough to read
    /// from the QR code and free of characters the short-token normalization would rewrite.
    static func isValidManualToken(_ token: String) -> Bool {
        let bytes = Array(token.utf8)
        guard bytes.count >= manualTokenMinLength, bytes.count <= manualTokenMaxLength else { return false }
        for b in bytes {
            guard (b >= 0x30 && b <= 0x39) || (b >= 0x41 && b <= 0x5A) else { return false }
        }
        if bytes.count == shortTokenLength && !isShortToken(token) { return false }
        return true
    }

    static func normalizedManualToken(_ candidate: String) -> String? {
        guard let normalized = normalizeManualToken(candidate), isValidManualToken(normalized) else {
            return nil
        }
        return normalized
    }

    static let manualTokenRequirement = "Access token must be 6-32 letters or digits (a 6-character token cannot contain O, I, or L)."

    // MARK: TOTP passcodes

    static let totpCodeLength = 6

    /// Digits a viewer typed for 2FA, with spaces/hyphens dropped; nil for anything but 6 digits.
    static func normalizeTOTPInput(_ candidate: String) -> String? {
        var digits = ""
        for raw in candidate.utf8 {
            if raw == 0x20 || raw == 0x09 || raw == 0x0A || raw == 0x0D || raw == 0x2D { continue }
            guard raw >= 0x30 && raw <= 0x39 else { return nil }
            digits.unicodeScalars.append(UnicodeScalar(raw))
        }
        return digits.count == totpCodeLength ? digits : nil
    }

    static func isValidTOTPInput(_ candidate: String) -> Bool {
        normalizeTOTPInput(candidate) != nil
    }

    static func constantTimeEqual(_ a: String, _ b: String) -> Bool {
        let lhs = Array(a.utf8)
        let rhs = Array(b.utf8)
        guard !lhs.isEmpty, lhs.count == rhs.count else { return false }
        var diff: UInt8 = 0
        for i in 0..<lhs.count {
            diff |= lhs[i] ^ rhs[i]
        }
        return diff == 0
    }
}

struct DirectNetworkInterface: Equatable, Sendable {
    let name: String
    let address: String
    let label: String
}

enum DirectNetwork {
    static func interfaces() -> [DirectNetworkInterface] {
        enumerateInterfaces(collectLinkLocal: false).active
    }

    static func resolveHostIP(hostHeader: String?, clientIP: String?) -> String? {
        let lists = enumerateInterfaces(collectLinkLocal: true)
        return resolveHostIP(
            hostHeader: hostHeader,
            clientIP: clientIP,
            active: lists.active,
            linkLocal: lists.linkLocal
        )
    }

    static func normalizeMappedIPv4(_ raw: String) -> String {
        var value = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if value.hasPrefix("["), value.hasSuffix("]") {
            value = String(value.dropFirst().dropLast())
        }
        if value.lowercased().hasPrefix("::ffff:") {
            let tail = String(value.dropFirst(7))
            let parts = tail.split(separator: ".")
            if parts.count == 4, parts.allSatisfy({ Int($0).map({ (0...255).contains($0) }) ?? false }) {
                return tail
            }
        }
        return value
    }

    static func resolveHostIP(
        hostHeader: String?,
        clientIP: String?,
        active: [DirectNetworkInterface],
        linkLocal: [DirectNetworkInterface]
    ) -> String? {
        guard !active.isEmpty || !linkLocal.isEmpty else { return nil }
        if let rawHost = hostHeader {
            let host = normalizeMappedIPv4(stripPort(rawHost))
            if let matched = active.first(where: { $0.address == host }) {
                return matched.address
            }
            if isLinkLocalIPv4(host),
               let matched = linkLocal.first(where: { $0.address == host }) {
                return matched.address
            }
        }
        if let rawClientIP = clientIP {
            let clientIP = normalizeMappedIPv4(rawClientIP)
            let clientParts = clientIP.split(separator: ".")
            if clientParts.count == 4,
               let a = Int(clientParts[0]), let b = Int(clientParts[1]),
               let c = Int(clientParts[2]), let d = Int(clientParts[3]),
               (0...255).contains(a), (0...255).contains(b),
               (0...255).contains(c), (0...255).contains(d) {
                let pool = (a == 169 && b == 254) ? linkLocal : active
                if !pool.isEmpty {
                    let prefix24 = "\(a).\(b).\(c)."
                    if let matched = pool.first(where: { $0.address.hasPrefix(prefix24) }) {
                        return matched.address
                    }
                    let prefix16 = "\(a).\(b)."
                    if let matched = pool.first(where: { $0.address.hasPrefix(prefix16) }) {
                        return matched.address
                    }
                }
            }
        }
        return active.first?.address
    }

    private static func enumerateInterfaces(
        collectLinkLocal: Bool
    ) -> (active: [DirectNetworkInterface], linkLocal: [DirectNetworkInterface]) {
        var pointer: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&pointer) == 0, let first = pointer else { return ([], []) }
        defer { freeifaddrs(first) }

        var seen: [String] = []
        var activeResults: [DirectNetworkInterface] = []
        var linkLocalResults: [DirectNetworkInterface] = []
        var cursor: UnsafeMutablePointer<ifaddrs>? = first
        while let current = cursor {
            defer { cursor = current.pointee.ifa_next }
            let flags = Int32(current.pointee.ifa_flags)
            guard (flags & IFF_UP) != 0,
                  (flags & IFF_RUNNING) != 0,
                  (flags & IFF_LOOPBACK) == 0,
                  let addr = current.pointee.ifa_addr,
                  addr.pointee.sa_family == UInt8(AF_INET) else { continue }

            var hostBuffer = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            guard getnameinfo(addr, socklen_t(addr.pointee.sa_len),
                              &hostBuffer, socklen_t(hostBuffer.count),
                              nil, 0, NI_NUMERICHOST) == 0 else { continue }
            let ip = String(cString: hostBuffer)
            let isLinkLocal = isLinkLocalIPv4(ip)
            if !isLinkLocal && isExcludedIPv4(ip) { continue }
            if isLinkLocal && !collectLinkLocal { continue }
            guard !seen.contains(ip) else { continue }
            seen.append(ip)

            let name = String(cString: current.pointee.ifa_name)
            let kind = classify(ip: ip, interfaceName: name)
            let item = DirectNetworkInterface(name: name, address: ip, label: "\(kind) · \(ip)")
            if isLinkLocal {
                linkLocalResults.append(item)
            } else {
                activeResults.append(item)
            }
        }

        let sortedActive = activeResults.insertionSorted { lhs, rhs in
            let lRank = sortRank(lhs)
            let rRank = sortRank(rhs)
            if lRank != rRank { return lRank < rRank }
            if lhs.name != rhs.name { return lhs.name < rhs.name }
            return lhs.address < rhs.address
        }
        let sortedLinkLocal = linkLocalResults.insertionSorted { lhs, rhs in
            let lEn = lhs.name.hasPrefix("en") ? 0 : 1
            let rEn = rhs.name.hasPrefix("en") ? 0 : 1
            if lEn != rEn { return lEn < rEn }
            if lhs.name != rhs.name { return lhs.name < rhs.name }
            return lhs.address < rhs.address
        }
        return (sortedActive, sortedLinkLocal)
    }

    static func shareURL(ip: String, port: UInt16, token: String) -> String {
        if DirectNetworkConfig.isShortToken(token) {
            return "http://\(ip):\(port)/t/\(token)"
        }
        return "http://\(ip):\(port)/?token=\(token)"
    }

    static func qrURL(ip: String, port: UInt16, token: String) -> String {
        if DirectNetworkConfig.isShortToken(token) {
            return "HTTP://\(ip):\(port)/T/\(token)"
        }
        return shareURL(ip: ip, port: port, token: token)
    }

    static func baseURL(ip: String, port: UInt16) -> String {
        "http://\(ip):\(port)"
    }

    /// Address handed to viewers. With TOTP on the seed token must never appear in the link,
    /// so the shared address is the bare origin and the passcode is a rolling 6-digit code.
    static func accessURL(ip: String, port: UInt16, token: String, totpEnabled: Bool) -> String {
        totpEnabled ? baseURL(ip: ip, port: port) : shareURL(ip: ip, port: port, token: token)
    }

    /// QR payload for the share card: TOTP enrollment code when 2FA is on, one-click link otherwise.
    static func accessQRURL(ip: String, port: UInt16, token: String, totpEnabled: Bool) -> String? {
        if totpEnabled {
            return TOTP.otpauthURL(token: token)
        }
        return qrURL(ip: ip, port: port, token: token)
    }

    static func isLinkLocalIPv4(_ ip: String) -> Bool {
        ip.hasPrefix("169.254.")
    }

    static func isExcludedIPv4(_ ip: String) -> Bool {
        ip.hasPrefix("127.") ||
        isLinkLocalIPv4(ip) ||
        ip.hasPrefix("198.18.") ||
        ip.hasPrefix("198.19.")
    }

    static func stripPort(_ authority: String) -> String {
        if authority.hasPrefix("[") {
            if let end = authority.firstIndex(of: "]") {
                return String(authority[authority.index(after: authority.startIndex)..<end])
            }
            return authority
        }
        if let colon = authority.lastIndex(of: ":") {
            return String(authority[..<colon])
        }
        return authority
    }

    private static func classify(ip: String, interfaceName: String) -> String {
        let parts = ip.split(separator: ".").compactMap { Int($0) }
        if parts.count == 4 {
            if parts[0] == 100 && (64...127).contains(parts[1]) {
                return "VPN"
            }
            if interfaceName.hasPrefix("utun") || interfaceName.hasPrefix("wg") || interfaceName.hasPrefix("zt") {
                return "VPN"
            }
            if parts[0] == 192 && parts[1] == 168 {
                return "LAN"
            }
            if parts[0] == 10 || (parts[0] == 172 && (16...31).contains(parts[1])) {
                return interfaceName.hasPrefix("en") ? "LAN" : "Private"
            }
        }
        return interfaceName
    }

    private static func sortRank(_ item: DirectNetworkInterface) -> Int {
        if item.label.hasPrefix("LAN") && item.name.hasPrefix("en") { return 0 }
        if item.label.hasPrefix("LAN") { return 1 }
        if item.label.hasPrefix("VPN") { return 2 }
        if item.label.hasPrefix("Private") { return 3 }
        return 4
    }
}

enum JSONObject {
    static func decode(_ data: Data) throws -> [String: Any] {
        guard let obj = try? JSONSerialization.jsonObject(with: data),
              let dict = obj as? [String: Any] else {
            throw PlatformError("Invalid JSON object.", status: 400)
        }
        return dict
    }

    static func bool(_ dict: [String: Any], _ key: String) -> Bool? {
        guard let num = dict[key] as? NSNumber, CFGetTypeID(num) == CFBooleanGetTypeID() else { return nil }
        return num.boolValue
    }

    static func int(_ dict: [String: Any], _ key: String) -> Int? {
        guard let num = dict[key] as? NSNumber, CFGetTypeID(num) != CFBooleanGetTypeID() else { return nil }
        return Int(exactly: num)
    }

    static func double(_ dict: [String: Any], _ key: String) -> Double? {
        guard let num = dict[key] as? NSNumber, CFGetTypeID(num) != CFBooleanGetTypeID() else { return nil }
        return num.doubleValue
    }

    static func optBool(_ dict: [String: Any], _ key: String) throws -> Bool? {
        guard let raw = dict[key], !(raw is NSNull) else { return nil }
        guard let v = bool(dict, key) else { throw PlatformError("Invalid \(key).", status: 400) }
        return v
    }

    static func optInt(_ dict: [String: Any], _ key: String) throws -> Int? {
        guard let raw = dict[key], !(raw is NSNull) else { return nil }
        guard let v = int(dict, key) else { throw PlatformError("Invalid \(key).", status: 400) }
        return v
    }

    static func optDouble(_ dict: [String: Any], _ key: String) throws -> Double? {
        guard let raw = dict[key], !(raw is NSNull) else { return nil }
        guard let v = double(dict, key), v.isFinite else { throw PlatformError("Invalid \(key).", status: 400) }
        return v
    }

    static func optString(_ dict: [String: Any], _ key: String) throws -> String? {
        guard let raw = dict[key], !(raw is NSNull) else { return nil }
        guard let v = raw as? String else { throw PlatformError("Invalid \(key).", status: 400) }
        return v
    }
}

private func writeAtomicPrivateFile(_ data: Data, to url: URL) throws {
    let dir = url.deletingLastPathComponent()
    let tmpPath = dir.appendingPathComponent(".\(url.lastPathComponent).\(UUID().uuidString).tmp").path
    let fd = Darwin.open(tmpPath, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0o600)
    guard fd >= 0 else {
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno))
    }
    var closed = false
    defer {
        if !closed { _ = Darwin.close(fd) }
    }
    guard Darwin.fchmod(fd, 0o600) == 0 else {
        let err = errno
        _ = Darwin.close(fd)
        closed = true
        _ = Darwin.unlink(tmpPath)
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(err))
    }
    let writeErr: Int32 = data.withUnsafeBytes { rawBuf in
        guard let base = rawBuf.baseAddress else { return 0 }
        var written = 0
        while written < rawBuf.count {
            let n = Darwin.write(fd, base.advanced(by: written), rawBuf.count - written)
            if n < 0 {
                if errno == EINTR { continue }
                return errno
            }
            written += n
        }
        return 0
    }
    if writeErr != 0 || Darwin.fsync(fd) != 0 {
        let err = writeErr != 0 ? writeErr : errno
        _ = Darwin.close(fd)
        closed = true
        _ = Darwin.unlink(tmpPath)
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(err))
    }
    let closeRc = Darwin.close(fd)
    closed = true
    if closeRc != 0 {
        let err = errno
        _ = Darwin.unlink(tmpPath)
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(err))
    }
    if Darwin.rename(tmpPath, url.path) != 0 {
        let err = errno
        _ = Darwin.unlink(tmpPath)
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(err))
    }
}

@_silgen_name("flock")
private func posixFlock(_ fd: Int32, _ op: Int32) -> Int32

private func acquirePrivateFileLock(for url: URL, createDir: Bool) throws -> Int32 {
    let dir = url.deletingLastPathComponent()
    if createDir {
        try FileManager.default.createDirectory(
            at: dir,
            withIntermediateDirectories: true,
            attributes: [.posixPermissions: 0o700]
        )
    }
    let uid = geteuid()
    var dst = stat()
    guard Darwin.lstat(dir.path, &dst) == 0,
          (dst.st_mode & S_IFMT) == S_IFDIR else {
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(ENOTDIR))
    }
    if dst.st_uid == uid {
        if createDir,
           dir.standardizedFileURL != FileManager.default.temporaryDirectory.standardizedFileURL,
           (dst.st_mode & 0o777) != 0o700 {
            guard Darwin.chmod(dir.path, 0o700) == 0 else {
                throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno))
            }
        }
    } else if !(dst.st_uid == 0 && (dst.st_mode & S_ISVTX) != 0) {
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(EACCES))
    }

    let lockPath = url.path + ".lock"
    let fd = Darwin.open(lockPath, O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0o600)
    guard fd >= 0 else {
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno))
    }
    var lst = stat()
    guard Darwin.fstat(fd, &lst) == 0,
          (lst.st_mode & S_IFMT) == S_IFREG,
          lst.st_uid == uid else {
        _ = Darwin.close(fd)
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(EACCES))
    }
    _ = Darwin.fchmod(fd, 0o600)
    while posixFlock(fd, LOCK_EX) != 0 {
        if errno == EINTR { continue }
        let err = errno
        _ = Darwin.close(fd)
        throw NSError(domain: NSPOSIXErrorDomain, code: Int(err))
    }
    return fd
}

private func releasePrivateFileLock(_ fd: Int32) {
    _ = posixFlock(fd, LOCK_UN)
    _ = Darwin.close(fd)
}

enum SettingsStore {
    private static let lock = NSLock()
    private static var cachedDeviceIDs: [String: String] = [:]

    static var localDeviceID: String? {
        loadOrCreateDeviceID()
    }

    static var defaultURL: URL {
        if let override = ProcessInfo.processInfo.environment["TAILREMOTE_SETTINGS_PATH"], !override.isEmpty {
            return URL(fileURLWithPath: override)
        }
        let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        return support.appending(path: "TailRemote/settings.json")
    }

    static func isValidDeviceID(_ raw: String?) -> Bool {
        guard let raw else { return false }
        let bytes = Array(raw.utf8)
        guard bytes.count >= 16 && bytes.count < 64 else { return false }
        for b in bytes {
            let ok = (b >= 0x30 && b <= 0x39)
                || (b >= 0x41 && b <= 0x5A)
                || (b >= 0x61 && b <= 0x7A)
                || b == 0x2D
            if !ok { return false }
        }
        return true
    }

    static func loadOrCreateDeviceID(from url: URL = defaultURL) -> String? {
        let cacheKey = url.standardizedFileURL.path
        lock.lock()
        if let cached = cachedDeviceIDs[cacheKey], Darwin.access(cacheKey, F_OK) == 0 {
            lock.unlock()
            return cached
        }
        lock.unlock()

        if let existing = readDictionary(from: url)["deviceId"] as? String,
           isValidDeviceID(existing) {
            lock.lock()
            cachedDeviceIDs[cacheKey] = existing
            lock.unlock()
            return existing
        }

        let created = UUID().uuidString.lowercased()
        var resolved: String?
        do {
            try update(at: url) { root in
                if let existing = root["deviceId"] as? String, isValidDeviceID(existing) {
                    resolved = existing
                } else {
                    root["deviceId"] = created
                    resolved = created
                }
            }
        } catch {
            return nil
        }
        guard let finalID = resolved, isValidDeviceID(finalID) else { return nil }
        lock.lock()
        cachedDeviceIDs[cacheKey] = finalID
        lock.unlock()
        return finalID
    }

    static func loadDirectNetwork(
        from url: URL = defaultURL,
        tailscaleInstalled: () -> Bool = { TSAccess.isInstalled() }
    ) -> DirectNetworkConfig {
        let root = readDictionary(from: url)
        if let sub = root["directNetwork"] as? [String: Any] {
            if var decoded = DirectNetworkConfig(dictionary: sub) {
                if decoded.port == 0 { decoded.port = DirectNetworkConfig.defaultPort }
                return decoded
            }
            if let enabled = JSONObject.bool(sub, "enabled") {
                let port = JSONObject.int(sub, "port").flatMap { (1...65535).contains($0) ? UInt16($0) : nil }
                    ?? DirectNetworkConfig.defaultPort
                let token = (sub["token"] as? String) ?? ""
                return DirectNetworkConfig(enabled: enabled, port: port, token: token)
            }
        }
        return DirectNetworkConfig(enabled: !tailscaleInstalled())
    }

    static func saveDirectNetwork(_ config: DirectNetworkConfig, to url: URL = defaultURL) throws {
        try update(at: url) { root in
            root["directNetwork"] = config.dictionary
        }
    }

    static func loadSkippedUpdateVersion(from url: URL = defaultURL) -> String? {
        readDictionary(from: url)["skippedUpdateVersion"] as? String
    }

    static func saveSkippedUpdateVersion(_ version: String?, to url: URL = defaultURL) {
        try? update(at: url) { root in
            if let version, !version.isEmpty {
                root["skippedUpdateVersion"] = version
            } else {
                root.removeValue(forKey: "skippedUpdateVersion")
            }
        }
    }

    static func update(at url: URL = defaultURL, _ mutate: (inout [String: Any]) -> Void) throws {
        lock.lock()
        defer { lock.unlock() }
        let lockFD = try acquirePrivateFileLock(for: url, createDir: true)
        defer { releasePrivateFileLock(lockFD) }
        var root = readDictionaryUnlocked(from: url)
        mutate(&root)
        try writeDictionaryUnlocked(root, to: url)
    }

    static func readDictionary(from url: URL = defaultURL) -> [String: Any] {
        lock.lock()
        defer { lock.unlock() }
        return readDictionaryUnlocked(from: url)
    }

    static func writeDictionary(_ dict: [String: Any], to url: URL = defaultURL) throws {
        lock.lock()
        defer { lock.unlock() }
        let lockFD = try acquirePrivateFileLock(for: url, createDir: true)
        defer { releasePrivateFileLock(lockFD) }
        try writeDictionaryUnlocked(dict, to: url)
    }

    private static func repairPrivatePermissions(for url: URL) {
        let uid = geteuid()
        let dir = url.deletingLastPathComponent()
        if dir.standardizedFileURL != FileManager.default.temporaryDirectory.standardizedFileURL {
            var dst = stat()
            if Darwin.lstat(dir.path, &dst) == 0,
               (dst.st_mode & S_IFMT) == S_IFDIR,
               dst.st_uid == uid,
               (dst.st_mode & 0o777) != 0o700 {
                _ = Darwin.chmod(dir.path, 0o700)
            }
        }
        var fst = stat()
        if Darwin.lstat(url.path, &fst) == 0,
           (fst.st_mode & S_IFMT) == S_IFREG,
           fst.st_uid == uid,
           (fst.st_mode & 0o777) != 0o600 {
            _ = Darwin.chmod(url.path, 0o600)
        }
    }

    private static func readDictionaryUnlocked(from url: URL) -> [String: Any] {
        repairPrivatePermissions(for: url)
        guard let data = try? Data(contentsOf: url),
              let dict = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            return [:]
        }
        return dict
    }

    private static func writeDictionaryUnlocked(_ dict: [String: Any], to url: URL) throws {
        let dir = url.deletingLastPathComponent()
        try FileManager.default.createDirectory(
            at: dir,
            withIntermediateDirectories: true,
            attributes: [.posixPermissions: 0o700]
        )
        repairPrivatePermissions(for: url)
        let data = try JSONSerialization.data(withJSONObject: dict, options: [.prettyPrinted, .sortedKeys])
        try writeAtomicPrivateFile(data, to: url)
    }
}

enum LocalKeyStore {
    static let headerName = "X-TailRemote-Local"
    static let keyByteCount = 32
    static let keyHexLength = keyByteCount * 2

    static var defaultURL: URL {
        SettingsStore.defaultURL
            .deletingLastPathComponent()
            .appendingPathComponent("local.key")
    }

    static func generateKey() -> String {
        var bytes = [UInt8](repeating: 0, count: keyByteCount)
        let status = SecRandomCopyBytes(kSecRandomDefault, bytes.count, &bytes)
        guard status == errSecSuccess else { return "" }
        let hex: [UInt8] = Array("0123456789abcdef".utf8)
        var chars = [UInt8]()
        chars.reserveCapacity(keyHexLength)
        for b in bytes {
            chars.append(hex[Int(b >> 4)])
            chars.append(hex[Int(b & 0x0F)])
        }
        return String(decoding: chars, as: UTF8.self)
    }

    static func isValidKey(_ key: String) -> Bool {
        let bytes = Array(key.utf8)
        guard bytes.count == keyHexLength else { return false }
        for b in bytes {
            let isDigit = b >= 0x30 && b <= 0x39
            let isLowerHex = b >= 0x61 && b <= 0x66
            if !isDigit && !isLowerHex { return false }
        }
        return true
    }

    private static func acquireLock(for url: URL, createDir: Bool) throws -> Int32 {
        try acquirePrivateFileLock(for: url, createDir: createDir)
    }

    private static func releaseLock(_ fd: Int32) {
        releasePrivateFileLock(fd)
    }

    static func write(_ key: String, to url: URL = defaultURL) throws {
        guard isValidKey(key) else {
            throw NSError(domain: NSPOSIXErrorDomain, code: Int(EINVAL))
        }
        let lockFD = try acquireLock(for: url, createDir: true)
        defer { releaseLock(lockFD) }
        try writeAtomicPrivateFile(Data((key + "\n").utf8), to: url)
    }

    static func read(from url: URL = defaultURL) -> String? {
        let uid = geteuid()
        let dir = url.deletingLastPathComponent()
        var dst = stat()
        guard Darwin.lstat(dir.path, &dst) == 0,
              (dst.st_mode & S_IFMT) == S_IFDIR,
              dst.st_uid == uid || (dst.st_uid == 0 && (dst.st_mode & S_ISVTX) != 0) else {
            return nil
        }
        let fd = Darwin.open(url.path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC)
        guard fd >= 0 else { return nil }
        defer { _ = Darwin.close(fd) }
        var fst = stat()
        guard Darwin.fstat(fd, &fst) == 0,
              (fst.st_mode & S_IFMT) == S_IFREG,
              fst.st_uid == uid,
              (fst.st_mode & 0o077) == 0,
              fst.st_size > 0,
              fst.st_size <= 256 else {
            return nil
        }
        var buf = [UInt8](repeating: 0, count: Int(fst.st_size))
        var total = 0
        while total < buf.count {
            let n = buf.withUnsafeMutableBytes { raw in
                Darwin.read(fd, raw.baseAddress!.advanced(by: total), raw.count - total)
            }
            if n < 0 {
                if errno == EINTR { continue }
                return nil
            }
            if n == 0 { break }
            total += n
        }
        let trimmed = String(decoding: buf.prefix(total), as: UTF8.self)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return isValidKey(trimmed) ? trimmed : nil
    }

    static func remove(at url: URL = defaultURL, matching expectedKey: String? = nil) {
        guard let lockFD = try? acquireLock(for: url, createDir: false) else { return }
        defer { releaseLock(lockFD) }
        if let expectedKey {
            guard let current = read(from: url),
                  DirectNetworkConfig.constantTimeEqual(current, expectedKey) else {
                return
            }
        }
        _ = Darwin.unlink(url.path)
    }
}
