cask "inline" do
  version "1.14"
  sha256 "2ebb8d2907418a211570c988133454b220bbd8dcdd9cfe71878ed36de793d235"

  url "https://github.com/LaxExe/Inline-MacOS-Win32Build/releases/download/v#{version}/Inline-v#{version}-macOS.dmg"
  name "Inline"
  desc "System-wide autocorrect that runs entirely on-device"
  homepage "https://github.com/LaxExe/Inline-MacOS-Win32Build"

  livecheck do
    url :url
    strategy :github_latest
  end

  depends_on arch: :arm64
  depends_on macos: :tahoe

  app "Inline.app"

  uninstall quit: "com.inline.mac"

  zap trash: [
    "~/Library/Application Support/Inline",
    "~/Library/Logs/Inline",
    "~/Library/Preferences/com.inline.mac.plist",
  ]

  caveats <<~EOS
    Inline is not signed with an Apple developer certificate yet. If macOS blocks it,
    open System Settings > Privacy & Security and choose Open Anyway.

    After an update, macOS may ask you to allow Accessibility and Input Monitoring again.
  EOS
end
