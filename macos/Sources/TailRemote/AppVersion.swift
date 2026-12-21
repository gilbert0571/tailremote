import Foundation

/// Version string shown to the user (Hub footer, status payload, update dialogs, CLI).
///
/// This is deliberately separate from `InstalledAppBundle`, which doubles as the gate for
/// automatic updates and therefore only accepts the official release bundle identifier.
/// Development bundles (e.g. `com.reddawn.tailremote.dev`) carry a real version stamped by
/// `build.sh`, so the UI should report it instead of falling back to a placeholder.
enum AppVersion {
    /// Used when the running binary was built without a stamped version (plain `swift build`).
    static let fallback = "dev"

    static let shortVersionKey = "CFBundleShortVersionString"

    /// Version stamped into `bundle`'s Info.plist, or nil when missing / malformed.
    /// Pre-release suffixes are allowed (`2.3.2-dev.2`) because `SemVer.parseStrict`
    /// truncates everything from the first `-`/`+` before validating the numeric core.
    static func bundleVersion(bundle: Bundle = .main) -> String? {
        guard let raw = bundle.infoDictionary?[shortVersionKey] as? String else { return nil }
        let version = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !version.isEmpty, SemVer.parseStrict(version) != nil else { return nil }
        return version
    }

    /// Best-effort version of the running build.
    static var display: String { bundleVersion() ?? fallback }
}
