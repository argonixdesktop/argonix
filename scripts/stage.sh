#!/bin/bash
# Add the artwork, fonts, wallpapers and session files to build/stage.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); src=$top; out=$top/build/stage; u=$src/src/Userspace/Argon
cs=$out/System/Library/CoreServices; tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
jobs=$tmp/jobs
r() { printf '%s\0' "$*" >> "$jobs"; }
# Inter comes first: pictures with words in them have it too, whatever fonts the computer has that builds
mkdir -p "$top/build/pkgcache"
zip=$top/build/pkgcache/Inter-4.1.zip
[ -s "$zip" ] || { curl -fsSL -o "$zip.part" https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip; mv "$zip.part" "$zip"; }
sha256sum -c --quiet <<< "$(cat "$top/scripts/inter.sha256")  $zip"
bsdtar -xf "$zip" -C "$tmp" extras/otf LICENSE.txt
echo "<fontconfig><dir>$tmp/extras/otf</dir><cachedir>$tmp/fontcache</cachedir></fontconfig>" > "$tmp/fonts.conf"; export FONTCONFIG_FILE=$tmp/fonts.conf
[ "$(fc-match -f '%{family[0]}' Inter)" = Inter ] || { echo "stage.sh: the font Inter is not found" >&2; exit 1; }
# the logo of Argonix takes the place of PureDarwin's bird everywhere
black=$top/icons/argonix-symbol-black.svg white=$top/icons/argonix-symbol-white.svg
res() { echo "$1.app/Contents/Resources"; }
d=$(res "$cs/Dock"); for s in "$u"/Dock/Resources/*.svg; do r -w 96 -h 96 "$s" -o "$d/$(basename "$s" .svg).png"; done
for n in folder folder-download; do r -w 128 -h 128 "$u/Finder/Resources/$n.svg" -o "$d/$n.png"; done
d=$(res "$cs/MenuBar")
for n in beak wifi volume search; do
    s=$u/MenuBar/Resources/$n.svg; if [ $n = beak ]; then s=$black; fi
    r -w 16 -h 16 --keep-aspect-ratio "$s" -o "$d/$n.png"; r -w 32 -h 32 --keep-aspect-ratio "$s" -o "$d/$n@2x.png"
done
r -w 192 -h 192 --keep-aspect-ratio "$black" -o "$d/logo-large.png"
r -w 192 -h 192 --keep-aspect-ratio "$white" -o "$d/logo-large-white.png"
r -w 44 -h 44 "$u/MenuBar/Resources/search.svg" -o "$d/search-large.png"
d=$(res "$cs/Finder")
rm -f "$d/extract-zip.py"
for s in "$u"/Finder/Resources/*.svg; do n=$(basename "$s" .svg); r -w 128 -h 128 "$s" -o "$d/$n.png"; r -w 32 -h 32 "$s" -o "$d/$n-small.png"; done
r -w 256 -h 256 "$u/Finder/Resources/files.svg" -o "$d/AppIcon.png"
d=$(res "$out/Applications/Settings")
for n in folder folder-download folder-documents folder-pictures folder-videos folder-music user-home user-desktop volume; do
    r -w 128 -h 128 "$u/Finder/Resources/$n.svg" -o "$d/$n.png"
    r -w 32 -h 32 "$u/Finder/Resources/$n.svg" -o "$d/$n-small.png"
done
for s in "$u"/Settings/Resources/colour/*.svg; do r -w 60 -h 60 "$s" -o "$d/$(basename "$s" .svg).png"; done
for s in "$u"/Settings/Resources/symbolic/*.svg; do
    n=$(basename "$s" .svg); size=48; t=$tmp/$n.svg
    case $n in
        beak) cp "$white" "$t"; n=beak-white; size=400 ;;
        search) cp "$s" "$t" ;;
        *) sed 's/<svg /<svg fill="#ffffff" /;s/#231F20/#ffffff/' "$s" > "$t" ;;
    esac
    r -w $size -h $size --keep-aspect-ratio "$t" -o "$d/$n.png"
done
r -w 256 -h 256 "$u/Settings/Resources/colour/settings.svg" -o "$d/AppIcon.png"
r -w 256 -h 256 "$u/Screenshot/Resources/screenshot.svg" -o "$(res "$out/Applications/Utilities/Screenshot")/AppIcon.png"
cp "$top/linux/whatsnew/whats-new.json" "$out/System/Library/CoreServices/WhatsNew.app/Contents/Resources/"; cp "$top"/linux/whatsnew/pictures/*.png "$out/System/Library/CoreServices/WhatsNew.app/Contents/Resources/"
rsvg-convert -f pdf -o "$out/Applications/Settings.app/Contents/Resources/testpage.pdf" "$top/linux/print/testpage.svg"
for a in TextEditor ImageViewer Disks Logs; do
    d=$tmp/app-$a; mkdir "$d"; r -w 256 -h 256 "$u/$a/Resources/${a,,}.svg" -o "$d/AppIcon.png"
    for s in "$u/$a"/Resources/*.svg; do b=$(basename "$s" .svg); r -w 128 -h 128 "$s" -o "$d/$b.png"; r -w 32 -h 32 "$s" -o "$d/$b-small.png"; done
done
r -w 256 -h 256 "$top/linux/android/android.svg" -o "$(res "$out/System/Library/CoreServices/AndroidInstaller")/AppIcon.png"
r -w 256 -h 256 "$top/linux/feedback/feedback.svg" -o "$(res "$out/Applications/Utilities/Feedback")/AppIcon.png"
r -w 256 -h 256 "$u/Terminal/Resources/terminal.svg" -o "$(res "$out/Applications/Utilities/Terminal")/AppIcon.png"
# made aside, the jobs take no spaces
d=$tmp/monitor; mkdir "$d"; m=$src/linux/monitor
for s in "$m"/glyphs/*.svg; do r -w 96 -h 96 "$s" -o "$d/$(basename "$s" .svg).png"; done
r -w 256 -h 256 "$u/Activity/Resources/activity.svg" -o "$d/AppIcon.png"
r -w 96 -h 96 --keep-aspect-ratio "$white" -o "$d/desktop.png"
d=$tmp/sysinfo; mkdir "$d"; r -w 256 -h 256 "$src/linux/icons/system-information.svg" -o "$d/AppIcon.png"
r -w 256 -h 256 "$src/linux/mail/app/mail.svg" -o "$(res "$out/Applications/Mail")/AppIcon.png"
r -w 256 -h 256 "$src/linux/assistant/app/assistant.svg" -o "$(res "$out/System/Library/CoreServices/Argonix")/AppIcon.png"
r -w 36 -h 36 "$src/linux/assistant/app/glyph.svg" -o "$(res "$out/System/Library/CoreServices/Argonix")/glyph.png"
r -w 256 -h 256 "$u/Calculator/Resources/calculator.svg" -o "$(res "$out/Applications/Calculator")/AppIcon.png"
d=$(res "$out/Applications/Calendar"); sed '/<text/d' "$src/linux/calendar/app/calendar.svg" > "$tmp/calendar.svg"
r -w 256 -h 256 "$tmp/calendar.svg" -o "$d/Plain.png"
sed 's/@MONTH@/JUL/;s/@DAY@/17/' "$src/linux/calendar/app/calendar.svg" > "$tmp/calendar-17.svg"; r -w 256 -h 256 "$tmp/calendar-17.svg" -o "$d/AppIcon.png"
# the installer, only the live image has it
d=$tmp/installer; mkdir "$d"
r -w 256 -h 256 "$u/Installer/Resources/installer.svg" -o "$d/AppIcon.png"
for n in black white; do r -w 400 -h 400 --keep-aspect-ratio "$top/icons/argonix-symbol-$n.svg" -o "$d/logo-$n.png"; done
# the startup picture and the login screen, linux/login
plymouth=$out/share/plymouth/themes/argon; mkdir -p "$plymouth" "$out/share/argon"
cp "$src"/linux/login/plymouth/argon.* "$plymouth/"; cp "$src"/linux/login/plymouth-quit.conf "$src"/linux/login/plymouth-quit-wait.conf "$src"/linux/login/argon-screen-hold.service "$src"/linux/login/greetd.toml "$src"/linux/volumes/50-argonix-volumes.rules "$out/share/argon/"
r -w 512 -h 512 --keep-aspect-ratio "$white" -o "$plymouth/logo.png"
# its outline as it draws itself, both halves at once. 215 is the way around one
halves=$(sed -n 's/.* d="\([^"]*\)".*/\1/p' "$white")
for n in {1..40}; do
    echo "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\"><path d=\"$halves\" fill=\"none\" stroke=\"#fff\" stroke-width=\"1.3\" stroke-linejoin=\"round\" stroke-dasharray=\"$((215 * n / 40)) 1000\"/></svg>" > "$tmp/draw-$n.svg"
    r -w 320 -h 320 "$tmp/draw-$n.svg" -o "$plymouth/draw-$n.png"
done
echo '<svg xmlns="http://www.w3.org/2000/svg" width="960" height="24"><rect width="960" height="24" rx="12" fill="#fff"/></svg>' > "$tmp/bar.svg"
r "$tmp/bar.svg" -o "$plymouth/bar.png"
# where the password of an encrypted disk goes, linux/disk. Two of its texts are twice as wide as the field
svg() { echo "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"$2\" height=\"96\">$3</svg>" > "$tmp/$1.svg"; r "$tmp/$1.svg" -o "$plymouth/$1.png"; }
svg field 672 '<rect x="1.5" y="1.5" width="669" height="93" rx="46.5" fill="#fff" fill-opacity=".14" stroke="#fff" stroke-opacity=".3" stroke-width="3"/>'
svg hint 672 '<text x="44" y="61" font-family="Inter" font-size="38" fill="#fff" fill-opacity=".55">Enter Password</text>'
svg wrong 1344 '<text x="672" y="58" text-anchor="middle" font-family="Inter" font-size="34" fill="#fff" fill-opacity=".8">Not right. Try again, or type the recovery key.</text>'
svg caps 1344 '<text x="672" y="58" text-anchor="middle" font-family="Inter" font-size="34" fill="#fff" fill-opacity=".8">Caps Lock is on.</text>'
echo '<svg xmlns="http://www.w3.org/2000/svg" width="48" height="48"><circle cx="24" cy="24" r="24" fill="#fff"/></svg>' > "$tmp/dot.svg"; r "$tmp/dot.svg" -o "$plymouth/dot.png"
xargs -0 -P 8 -I{} sh -c 'rsvg-convert $1' _ {} < "$jobs"
# the login screen and the desktop come up from the same logo
for a in loginwindow Dock; do cp "$plymouth/logo.png" "$(res "$out/System/Library/CoreServices/$a")/boot-logo.png"; done
cp "$tmp"/monitor/*.png "$(res "$out/Applications/Utilities/System Monitor")/"
cp "$tmp"/installer/*.png "$(res "$out/Applications/Install Argonix")/"
mkdir -p "$(res "$out/Applications/Utilities/System Information")"; for n in "Text Editor" "Image Viewer" Utilities/Disks Utilities/Logs; do a=${n##*/}; cp "$tmp/app-${a// /}"/*.png "$(res "$out/Applications/$n")/"; done
cp "$tmp"/sysinfo/*.png "$(res "$out/Applications/Utilities/System Information")/"

mkdir -p "$out/System/Library/Desktop Pictures/.thumbnails" "$out/System/Library/Fonts" "$out/Library/Preferences" "$out/etc/fonts"
pictures=$top/build/pictures
[ -d "$pictures" ] || "$top/scripts/env.sh" python3 "$u/Dock/DesktopPictures/render.py" "$u/Dock/DesktopPictures/gradients.js" "$pictures" 2560 1600
for j in "$pictures"/*.jpg "$top/wallpapers"/*.jpg; do
    cp "$j" "$out/System/Library/Desktop Pictures/"
    djpeg -scale 1/8 "$j" | cjpeg -quality 88 > "$out/System/Library/Desktop Pictures/.thumbnails/$(basename "$j")"
done

# the sounds, made anew only when their recipe changed
sounds=$out/System/Library/Sounds
[ -d "$sounds" ] && [ "$sounds" -nt "$src/linux/sounds/make-sounds.py" ] || { rm -rf "$sounds"; mkdir -p "$sounds"; python3 -I "$src/linux/sounds/make-sounds.py" "$sounds"; touch "$sounds"; }

faces="$out/Library/User Pictures/PureDarwin"
[ -d "$faces" ] || { mkdir -p "$faces"; python3 "$u/loginwindow/make-pictures.py" "$faces"; }

# Inter, the interface font: the static faces, AppKit's FreeType path takes no variable font
mkdir -p "$out/System/Library/Fonts/Inter" "$out/System/Library/Fonts/SourceCodePro"
rm -f "$tmp"/extras/otf/InterDisplay*; cp "$tmp"/extras/otf/Inter-*.otf "$tmp/LICENSE.txt" "$out/System/Library/Fonts/Inter/"
find "$top/build/deps/usr/share/fonts" -iname 'SourceCodePro*.otf' -exec cp {} "$out/System/Library/Fonts/SourceCodePro/" \;

# the page of licences in Settings, linux/settings/licences.tsv lists them
l=$(res "$out/Applications/Settings")/licences; mkdir -p "$l"; fw=$src/src/Frameworks up=$top/src/ThirdParty
cp "$src/linux/settings/licences.tsv" "$l/list.tsv"
{ cat "$src/linux/settings/argonix-licence.txt"; cat "$top/LICENSES/BSD-2-Clause.txt"; printf '\n%s\n\n' "$(printf -- '-%.0s' {1..76})"; cat "$top/LICENSES/MPL-2.0.txt"; } > "$l/argonix.txt"
cp "$src/NOTICE" "$l/puredarwin-notice.txt"; cp "$src/PUREDARWIN_LICENSE.txt" "$l/puredarwin.txt"; cp "$src/APPLE_LICENSE.txt" "$l/apple.txt"
cp "$fw/AppKit/LICENSE" "$l/appkit.txt"; cp "$fw/QuartzCore/LICENSE" "$l/quartzcore.txt"; cp "$up/libobjc2/COPYING" "$l/libobjc2.txt"; cp "$up/lzfse/LICENSE" "$l/lzfse.txt"
cp "$src/src/ThirdParty/neuswc/LICENSE" "$l/neuswc.txt"; cp "$src/src/ThirdParty/neuwld/COPYING" "$l/neuwld.txt"
{ cat "$u/ICON-CREDITS"; echo; cat "$u/Settings/Resources/TRENTA-LICENSE"; } > "$l/trenta.txt"
cp "$tmp/LICENSE.txt" "$l/inter.txt"; cat "$top"/build/deps/usr/share/licenses/adobe-source-code-pro-fonts/* > "$l/sourcecodepro.txt"

cat > "$out/etc/fonts/argon.conf" <<'FC'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
  <include ignore_missing="yes">/etc/fonts/fonts.conf</include>
  <dir prefix="relative">../../System/Library/Fonts</dir>
  <cachedir prefix="xdg">argon-fontconfig</cachedir>
</fontconfig>
FC
version=$(cat "$top/VERSION")
cat > "$cs/SystemVersion.plist" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>ProductBuildVersion</key><string>$(git -C "$src" rev-parse --short HEAD)</string>
<key>ProductName</key><string>Argonix</string>
<key>ProductUserVisibleVersion</key><string>$version</string>
<key>ProductVersion</key><string>$version</string>
</dict></plist>
PL
echo "staged: $(tr -cd '\0' < "$jobs" | wc -c) images, version $version"
sed "s|@argonRoot@|\$(cd \"\$(dirname \"\$(readlink -f \"\$0\")\")/..\" \&\& pwd)|" "$src/linux/argon-session" > "$out/bin/argon-session"; chmod 755 "$out/bin/argon-session"
sed "s|@argonRoot@|\"\$(cd \"\$(dirname \"\$(readlink -f \"\$0\")\")/..\" \&\& pwd)\"|" "$src/linux/login/argon-login" > "$out/bin/argon-login"; chmod 755 "$out/bin/argon-login"
install -m755 "$src/linux/login/argon-display-wait" "$out/bin/"
rm -f "$out"/bin/argonix-*.py   # some of an earlier build are Rust programs now
install -m755 "$top"/build/rust/release/argonix-{android,archive,assistant,bridge,disk,disks,feedback,history,image,mail-notify,maild,mailview,printers,scan,share,sharing,update} "$out/bin/"
# the same libraries for newer processors, configure.py. All or none: one that is missing would come from the other set
fast=$out/lib/glibc-hwcaps/x86-64-v3; rm -rf "$out/lib/glibc-hwcaps"; mkdir -p "$fast"
for f in "$out"/lib/lib*.so*; do f=$(basename "$f"); [ $f = libobjc.so ] || install -m755 "$top/build/v3/stage/lib/$f" "$fast/"; done
# libargonobjc replaces functions of the libraries after it
[[ "$(readelf -d "$top/build/rust/release/Mail" | grep -m1 NEEDED)" = *libargonobjc.so* ]] || { echo "Mail: libargonobjc.so has to be loaded first"; exit 1; }
install -Dm755 "$top/build/rust/release/Mail" "$out/Applications/Mail.app/Contents/MacOS/Mail"
install -m755 "$src/linux/update/argonix-update-check" "$src/linux/update/argonix-browser" "$src/linux/addons/argonix-addon" "$src/linux/installer/argonix-install" "$src/linux/timezone/argonix-timezone" "$src/linux/boot/argonix-snapshots" "$src/linux/firewall/argonix-firewall" "$src/linux/remotelogin/argonix-remote-login" "$src/linux/login/argonix-autologin" "$src/linux/graphics/argonix-graphics" "$out/bin/"
install -m755 "$src/linux/assistant/argonix-mic" "$out/bin/"; install -m644 "$src/linux/assistant/argonix-mic.conf" "$out/lib/"
install -m644 "$src"/linux/assistant/argonix-name{.bin,s.txt} "$out/bin/"
ln -sfn argonix-maild "$out/bin/argonix-mail"
"$top/scripts/limine.sh"
