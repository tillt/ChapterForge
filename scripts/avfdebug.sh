#!/usr/bin/env bash
# Usage: AVF_INPUT=path/to/input.m4a

set -euo pipefail

FILE_IN="${AVF_INPUT:-}"
TMPDIR_SAFE="${TMPDIR:-/tmp}"
export SWIFT_MODULE_CACHE_PATH="${SWIFT_MODULE_CACHE_PATH:-$TMPDIR_SAFE/swift_module_cache}"
export CLANG_MODULE_CACHE_PATH="${CLANG_MODULE_CACHE_PATH:-$TMPDIR_SAFE/clang_module_cache}"
export XDG_CACHE_HOME="${XDG_CACHE_HOME:-$TMPDIR_SAFE}"
export OBJC_DISABLE_INITIALIZE_FORK_SAFETY=YES
mkdir -p "$SWIFT_MODULE_CACHE_PATH" "$CLANG_MODULE_CACHE_PATH"

if [ -z "$FILE_IN" ] ]; then
  echo "AVF_INPUT env var must be set" >&2
  exit 1
fi
if [ ! -f "$FILE_IN" ]; then
  echo "input not found: $FILE_IN" >&2; exit 1
fi


SWIFT_SRC="$(mktemp "$TMPDIR_SAFE/avf_urltext.XXXXXX.swift")"
cat >"$SWIFT_SRC" <<'SWIFT'
import AVFoundation
import Foundation

let path = ProcessInfo.processInfo.environment["AVF_FILE"] ?? ""
if path.isEmpty {
    fputs("AVF_FILE not set\n", stderr)
    exit(1)
}
let url = URL(fileURLWithPath: path)
let asset = AVURLAsset(url: url)

print("AVF dump for \(path)")
for t in asset.tracks {
    print("track id=\(t.trackID) media=\(t.mediaType.rawValue) language=\(t.languageCode ?? "nil")")
}

let groups = asset.chapterMetadataGroups(bestMatchingPreferredLanguages: Locale.preferredLanguages)
print("chapters=\(groups.count)")
for (idx, group) in groups.enumerated() {
    let tr = group.timeRange
    let start = CMTimeGetSeconds(tr.start)
    let dur = CMTimeGetSeconds(tr.duration)
    print(String(format: "[%02d] start=%.3f dur=%.3f", idx, start, dur))
    for item in group.items {
        let key = item.commonKey?.rawValue ?? (item.key?.description ?? "(no key)")
        let ident = item.identifier?.rawValue ?? "(no ident)"
        var val: String = "(non-string)"
        if let s = item.stringValue {
            val = s
        } else if let d = item.dataValue {
            val = "data len=\(d.count)"
        }
        let extra = item.extraAttributes ?? [:]
        let locale = item.locale?.identifier ?? "nil"
        print("  item key=\(key) ident=\(ident) locale=\(locale) value=\(val) extra=\(extra)")
    }
}

// Dump raw text samples for every text track so the shell harness can grep payloads.
let textTracks = asset.tracks(withMediaType: .text)
for t in textTracks {
    guard let reader = try? AVAssetReader(asset: asset) else { continue }
    let output = AVAssetReaderTrackOutput(track: t, outputSettings: nil)
    reader.add(output)
    if !reader.startReading() { continue }
    while let sb = output.copyNextSampleBuffer() {
        let pts = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sb))
        let dur = CMTimeGetSeconds(CMSampleBufferGetDuration(sb))
        if let bb = CMSampleBufferGetDataBuffer(sb) {
            let len = CMBlockBufferGetDataLength(bb)
            var data = Data(count: len)
            data.withUnsafeMutableBytes { (ptr: UnsafeMutableRawBufferPointer) in
                _ = CMBlockBufferCopyDataBytes(bb, atOffset: 0, dataLength: len, destination: ptr.baseAddress!)
            }
            let text = String(data: data, encoding: .utf8) ?? "<non-utf8 len=\(len)>"
            print(String(format: "sample track=%d pts=%.3f dur=%.3f payload=%@", t.trackID, pts, dur, text))
        }
    }
}
SWIFT

trap 'rm -f "$SWIFT_SRC"' EXIT
LOG_OUT=$(AVF_FILE="$FILE_IN" swift "$SWIFT_SRC")
echo "$LOG_OUT"
