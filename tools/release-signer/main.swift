// amicrab-release-signer: the one AmiCrab release signing key, kept in the
// macOS login Keychain of the build machine (docs/RELEASE.md).
//
// The private key is an Ed25519 key (CryptoKit Curve25519.Signing). It is
// created here, stored here as one generic password item and only ever used
// here: it is never written to stdout, stderr, a file, an argument or the
// environment. Only the public key and signatures leave this program.
//
//   amicrab-release-signer init
//       Creates the key once. Refused (exit 6) when the item exists: a key
//       is never regenerated or overwritten. Prints "pub <64 hex>".
//   amicrab-release-signer public
//       Prints "pub <64 hex>" (exit 3: no key).
//   amicrab-release-signer sign --pub <64 hex>
//       Reads the message from stdin (at most 16384 bytes) and prints
//       "sig <128 hex>". Refused (exit 4) when the stored key is not the one
//       named by --pub, so a wrong or replaced key never signs a release.
//
// The item: service "amicrab-release-signing", account "ed25519-release",
// created with the Keychain's default access (only this program may read it
// without asking). User interaction is switched off and a watchdog ends
// the program after 30 seconds, so it never waits for a dialog: a locked
// Keychain or an access that would need confirmation fails (exit 5).
//
// Exit codes: 0 ok, 1 other error, 2 usage, 3 no key, 4 wrong key,
// 5 Keychain refused (locked, needs confirmation), 6 key exists.
//
// --test-keychain PATH (before the command) uses a disposable keychain
// file instead of the login Keychain, for the tests only: PATH must end in
// ".amicrab-test.keychain-db" and lie in a temporary directory; it is
// created with a fixed throwaway password if missing. "discard" deletes it.
// The login Keychain is not opened at all in that mode.
import CryptoKit
import Darwin
import Foundation
import Security

let service = "amicrab-release-signing"
let account = "ed25519-release"
let label = "AmiCrab release signing key (Ed25519)"
let maxMessage = 16384

enum Exit: Int32 { case ok = 0, other = 1, usage = 2, noKey = 3, wrongKey = 4, refused = 5, exists = 6 }

func die(_ code: Exit, _ message: String) -> Never {
    FileHandle.standardError.write(("amicrab-release-signer: " + message + "\n").data(using: .utf8)!)
    exit(code.rawValue)
}

func hex(_ data: Data) -> String { data.map { String(format: "%02x", $0) }.joined() }

func unhex(_ s: String) -> Data? {
    guard s.count % 2 == 0, s.allSatisfy({ "0123456789abcdef".contains($0) }) else { return nil }
    var out = Data()
    var i = s.startIndex
    while i < s.endIndex {
        let j = s.index(i, offsetBy: 2)
        out.append(UInt8(s[i..<j], radix: 16)!)
        i = j
    }
    return out
}

func statusText(_ status: OSStatus) -> String {
    let text = SecCopyErrorMessageString(status, nil) as String? ?? "error"
    return "\(text) (\(status))"
}

// Keychain errors that mean "would need a person": locked, confirmation.
func refusal(_ status: OSStatus) -> Bool {
    return status == errSecInteractionNotAllowed || status == errSecAuthFailed ||
        status == errSecUserCanceled || status == errSecInteractionRequired
}

// No dialog, ever; and never longer than 30 seconds.
signal(SIGALRM, SIG_DFL)
alarm(30)
SecKeychainSetUserInteractionAllowed(false)

var argv = Array(CommandLine.arguments.dropFirst())
var testKeychain: SecKeychain? = nil

func openTestKeychain(_ path: String, create: Bool) -> SecKeychain? {
    let url = URL(fileURLWithPath: path)
    guard path.hasPrefix("/"), url.lastPathComponent.hasSuffix(".amicrab-test.keychain-db") else {
        die(.usage, "--test-keychain must be an absolute path ending in .amicrab-test.keychain-db")
    }
    let dir = url.deletingLastPathComponent().resolvingSymlinksInPath().path
    var roots = [NSTemporaryDirectory(), "/private/tmp"]
    if let t = ProcessInfo.processInfo.environment["TMPDIR"], t.hasPrefix("/") { roots.append(t) }
    let inTemp = roots.contains { root in
        let r = URL(fileURLWithPath: root).resolvingSymlinksInPath().path
        return dir == r || dir.hasPrefix(r + "/")
    }
    guard inTemp else {
        die(.usage, "--test-keychain must lie in the temporary directory")
    }
    let password = "amicrab-disposable-test-keychain"
    var kc: SecKeychain?
    if FileManager.default.fileExists(atPath: path) {
        let st = SecKeychainOpen(path, &kc)
        guard st == errSecSuccess, let k = kc else { die(.other, "test keychain: \(statusText(st))") }
        let u = SecKeychainUnlock(k, UInt32(password.utf8.count), password, true)
        guard u == errSecSuccess else { die(.other, "test keychain unlock: \(statusText(u))") }
        return k
    }
    if !create { return nil }
    let st = SecKeychainCreate(path, UInt32(password.utf8.count), password, false, nil, &kc)
    guard st == errSecSuccess, let k = kc else { die(.other, "test keychain create: \(statusText(st))") }
    return k
}

if argv.first == "--test-keychain" {
    guard argv.count >= 3 else { die(.usage, "--test-keychain PATH COMMAND") }
    let path = argv[1]
    argv.removeFirst(2)
    if argv == ["discard"] {
        if let k = openTestKeychain(path, create: false) {
            let st = SecKeychainDelete(k)
            guard st == errSecSuccess else { die(.other, "test keychain delete: \(statusText(st))") }
        }
        print("discarded")
        exit(0)
    }
    testKeychain = openTestKeychain(path, create: true)
}

func baseQuery() -> [String: Any] {
    var q: [String: Any] = [
        kSecClass as String: kSecClassGenericPassword,
        kSecAttrService as String: service,
        kSecAttrAccount as String: account,
    ]
    if let k = testKeychain { q[kSecMatchSearchList as String] = [k] }
    return q
}

// The stored key, or nil when there is none. Exits on any other failure.
func loadKey() -> Curve25519.Signing.PrivateKey? {
    var q = baseQuery()
    q[kSecReturnData as String] = true
    q[kSecMatchLimit as String] = kSecMatchLimitOne
    q[kSecUseAuthenticationUI as String] = kSecUseAuthenticationUIFail
    var result: CFTypeRef?
    let st = SecItemCopyMatching(q as CFDictionary, &result)
    if st == errSecItemNotFound { return nil }
    if refusal(st) { die(.refused, "the Keychain refused access without a dialog (locked, or this is not the program that created the key): \(statusText(st)); nothing was signed") }
    guard st == errSecSuccess, var data = result as? Data else { die(.other, "Keychain: \(statusText(st))") }
    defer { data.resetBytes(in: 0..<data.count) }
    guard data.count == 32, let key = try? Curve25519.Signing.PrivateKey(rawRepresentation: data) else {
        die(.other, "the Keychain item \(service)/\(account) does not hold an Ed25519 key; it is left untouched")
    }
    return key
}

func requireKey() -> Curve25519.Signing.PrivateKey {
    guard let key = loadKey() else {
        die(.noKey, "no release signing key in the Keychain (service \(service), account \(account)); run the one-time init")
    }
    return key
}

guard let command = argv.first else { die(.usage, "init | public | sign --pub HEX") }
switch command {
case "init":
    guard argv.count == 1 else { die(.usage, "init takes no arguments") }
    if loadKey() != nil { die(.exists, "a release signing key exists already; it is never regenerated or overwritten") }
    let key = Curve25519.Signing.PrivateKey()
    var raw = key.rawRepresentation
    var add = baseQuery()
    add.removeValue(forKey: kSecMatchSearchList as String)
    if let k = testKeychain { add[kSecUseKeychain as String] = k }
    add[kSecAttrLabel as String] = label
    add[kSecAttrDescription as String] = "Ed25519 private key"
    add[kSecValueData as String] = raw
    let st = SecItemAdd(add as CFDictionary, nil)
    raw.resetBytes(in: 0..<raw.count)
    if st == errSecDuplicateItem { die(.exists, "a release signing key exists already; it is never regenerated or overwritten") }
    if refusal(st) { die(.refused, "the Keychain refused to store the key without a dialog: \(statusText(st))") }
    guard st == errSecSuccess else { die(.other, "Keychain: \(statusText(st))") }
    guard let back = loadKey(), back.publicKey.rawRepresentation == key.publicKey.rawRepresentation else {
        die(.other, "the stored key does not read back")
    }
    print("pub " + hex(key.publicKey.rawRepresentation))
case "public":
    guard argv.count == 1 else { die(.usage, "public takes no arguments") }
    print("pub " + hex(requireKey().publicKey.rawRepresentation))
case "sign":
    guard argv.count == 3, argv[1] == "--pub", let want = unhex(argv[2]), want.count == 32 else {
        die(.usage, "sign --pub <64 lowercase hex digits>")
    }
    var message = Data()
    while true {
        let chunk = FileHandle.standardInput.readData(ofLength: maxMessage + 1 - message.count)
        if chunk.isEmpty { break }
        message.append(chunk)
        if message.count > maxMessage { die(.usage, "message larger than \(maxMessage) bytes") }
    }
    if message.isEmpty { die(.usage, "empty message") }
    let key = requireKey()
    let pub = key.publicKey.rawRepresentation
    if pub != want {
        die(.wrongKey, "the Keychain key (pub \(hex(pub))) is not the trusted release key (pub \(hex(want))); nothing was signed")
    }
    guard let sig = try? key.signature(for: message), key.publicKey.isValidSignature(sig, for: message) else {
        die(.other, "signing failed")
    }
    print("sig " + hex(sig))
default:
    die(.usage, "init | public | sign --pub HEX")
}
exit(0)
