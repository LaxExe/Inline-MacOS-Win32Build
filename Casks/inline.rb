cask "inline" do
  version "1.15"
  sha256 "3199293c62478176b65a923a29c034274830b000204bced06c0f9892a2a37fa6"

  url "https://github.com/LaxExe/Inline-MacOS-Win32Build/releases/download/v#{version}/Inline-v#{version}-macOS.dmg"
  name "Inline"
  desc "System-wide autocorrect that runs entirely on-device"
  homepage "https://github.com/LaxExe/Inline-MacOS-Win32Build"

  livecheck do
    url :url
    strategy :github_latest
  end

  depends_on macos: :monterey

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
