# Changelog

Changes in the [alex-286 fork](https://github.com/alex-286/browservice) of Browservice. For the
releases of the original project up to 0.9.12.2, see the News section of the [README](README.md)
and the [original releases page](https://github.com/ttalvitie/browservice/releases).

## Unreleased

### New

- Ad blocking, on by default (a change in behavior): web pages can no longer load the ads and
  trackers listed in the filter lists EasyList and EasyPrivacy by the EasyList authors
  (https://easylist.to/). Pages load faster and fewer images are sent to the client; on news
  sites, pages made 60 to 90 % fewer requests in our tests. Browservice downloads the lists when
  it first starts, keeps them in the folder `adblock` of its data folder and checks for new
  versions as often as each list asks (every 4 days), without downloading an unchanged list again.
  A new shield button right of the bookmark button turns ad blocking off for the site of the
  current page and its subdomains (and on again); Browservice remembers these sites. `--adblock=no` turns ad blocking
  off everywhere; `--adblock-lists=URL/PATH,...` uses other lists in Adblock Plus syntax instead. Blocked ads may leave empty spaces, as page elements are not hidden. See
  [Ad blocking](README.md#ad-blocking) in the README. Upstream issues
  [#18](https://github.com/ttalvitie/browservice/issues/18),
  [#45](https://github.com/ttalvitie/browservice/issues/45),
  [#110](https://github.com/ttalvitie/browservice/issues/110) and
  [#127](https://github.com/ttalvitie/browservice/issues/127).
- The patched CEF has a new patch that passes the lists to Chromium's subresource filter, so this
  release comes with new patched CEF tarballs; Browservice built against older ones or a stock CEF
  starts as before, but does not block with these lists.

## 0.9.14.0 (2026-12-19)

Faster browsing, above all on slow clients and slow connections: Browservice sends only the parts
of the view that changed and nothing while the page stands still, has a new automatic image
quality (AUT), and asks web pages to skip decorative animations. The mouse wheel, the PS3's right
analog stick and swipes on touch screens now scroll the page in more browsers. The embedded
browser is the same CEF 158 as in 0.9.13.0; the patched CEF tarballs are not attached again: use
those of 0.9.13.0.

### New

- Frame log for performance measurements: with `--vice-opt-frame-log=FILE`, the retrojsvice
  plugin appends one line of JSON per image response to FILE, with the time the request arrived,
  the number of new input events in it, which frame was sent and whether it was new, the image
  format, quality, size in bytes, the time the frame was captured and how long compressing it
  took, and the times the response was handed over and fully written. The gap until the next
  request shows how long the client needs to load and show an image. Off by default.

### Faster

- Browservice no longer sends the same picture again when nothing changed. Before, a page that
  stood still still cost a full screen image every 2 seconds (60 to 100 kB/s on an 800x600
  view), and each key press or mouse click sent the old picture once more before the new one.
  The page now tells the server which image it shows, and if that is still the newest one, the
  server answers with a tiny "unchanged" image of a few pixels that the page keeps hidden. To be
  safe, a full image is still sent every 30 seconds. Browsers that do not report image sizes
  when an image has loaded keep the old behavior.
- When only a small part of the view changes, such as a typed letter, a blinking text cursor or
  a small animation, Browservice sends only that part instead of the whole view. The page lays it
  over the last full image and drops older parts that it covers; when eight parts are shown, or
  when more than half the view changed, a full image follows. Slow computers show changes
  sooner, because they no longer decode the whole view each time, and much less data is sent.
  The page uses this only after it has seen that the browser keeps the small cookie that tells
  it where a part belongs; otherwise it keeps getting full images.
- The tiny "unchanged" image is now a GIF of about 40 bytes instead of a JPEG of about 630
  bytes, so a page that stands still or is waiting for input sends even less data.
- Key presses and clicks show up one network round trip sooner. The request that carries the
  input now waits up to 0.1 seconds for the picture the input changes and brings it back, instead
  of returning at once with no change and leaving the picture to the next request. This matters
  on slow connections: with 50 ms of extra network delay, a typed letter shows after about 60
  instead of 100 ms. The page drops an image that is still loading when it sends input, as it
  does with each turn of the mouse wheel on a slow connection; such a request no longer gets the
  same image once more (on a slow connection, seconds of transfer) but waits for the new picture
  too.
- Web pages are now told that the user prefers reduced motion (the CSS media feature
  `prefers-reduced-motion`), so pages that honor it skip decorative animations, and fewer images
  have to be sent. On ebay.de the data sent dropped from 350 to 4 kB/s, on stripe.com from 926 to
  51 kB/s; most of the other pages tried did not animate anyway. On such pages, carousels may
  no longer turn by themselves. The new option `--reduced-motion=no` turns this off.
- PNG images are compressed by up to 16 threads instead of 4, and the number can be set with
  `--vice-opt-png-threads=COUNT`. A thread gets at least 64 image rows, and there are never
  more threads than the processor runs at once, so small images, such as a blinking cursor,
  use one thread: before, they were cut into 4 strips, which made them slower and larger. On a
  16-core server, compressing a PNG frame of a scrolling page takes 2.5 instead of 6.3 ms at
  1920x1080 and 1.0 instead of 1.8 ms at 800x600, and a blinking cursor needs half the bytes.
- New image quality "AUT" (automatic) in the quality selector, also as
  `--vice-opt-default-quality=auto`; the default stays PNG. AUT sends PNG images, but while
  large parts of the view keep changing, such as while scrolling, it sends JPEG images (when
  scrolling with the mouse wheel, from the first image on), and 0.7 seconds after the view
  stands still it sends the parts shown as JPEG once more as PNG, so the picture is then as
  sharp as with PNG. While a video or another animation keeps moving, AUT sends only the moving
  part as JPEG, even if it is larger than half the view, and the parts beside it that were sent
  as JPEG before turn sharp after 0.7 seconds as well. On an 800x600 view, 33 seconds of a
  640x400 video take 34 instead of 79 MB (a 360x240 one 13 instead of 22 MB), and the rest of the
  page stays sharp. Typing and other small changes stay PNG. The JPEG quality starts at 80 and
  goes down to 30 while the client needs long for each image and smaller images do arrive
  sooner, which shows that the network, not the client, is the bottleneck; the longer each image
  takes, the larger the step, so on a slow connection the quality fits after a few seconds of
  scrolling. In Internet Explorer 5.5 on a Windows 98 PC, with 20 ms of extra delay and the
  change to input requests above, the first picture after a turn of the mouse wheel shows after
  0.4 instead of 0.65 seconds at 10 Mbit/s and after 0.9 to 1.0 instead of 1.2 to 1.4 seconds
  at 5 Mbit/s. With 4 Mbit/s, scrolling a text page shows 8.2 instead of 2.3 images per second
  (PNG) or 4.0 (JPEG 80).

### Changed

- The arrows of the quality selector, the mouse wheel and the Up and Down keys now go through
  the JPEG qualities in steps of 10 (10, 20, ... 100, then PNG and AUT) instead of 1, so 12 steps
  instead of 93 cover the whole range: from JPEG 80, AUT is 4 clicks away instead of 22. Any
  value from 10 to 100 can still be typed into the selector or set with
  `--vice-opt-default-quality`; from such a value an arrow goes to the next multiple of 10.
  Holding an arrow now steps 5 instead of 20 times per second.
- For developers: the script of the retrojsvice client page (`html/main.html`, 1200 lines) is now
  kept in parts in `html/main` (image loading, events, touch scrolling, wheel trap, address bar
  and so on), which the build puts together with the new template line `%-include FILE-%`. The
  page that browsers receive stays one page, as before.

### Fixes

- The right analog stick of the PS3 now scrolls the page, and so does the mouse wheel in Opera 10
  and other browsers that only have the older "mousewheel" event. The client page listened for
  that event only in Chrome, Firefox and Internet Explorer and for the newer "wheel" event
  everywhere else, which these browsers do not have; scrolling there only worked by dragging the
  scroll bar. (Opera 10 hides its support for the older event until a page uses it, so the client
  page now tests for it the way browsers reveal it.)
- On phones and tablets, swiping on the view now scrolls the page: the part of the page under the
  finger moves with it, as with a mouse wheel. Before, touch screens sent nothing for a swipe, so
  the only way to scroll was dragging the page's narrow scroll bar, which the phone's own scroll
  bar could cover. Taps stay clicks; swipes with two fingers, on the bar below the view, or while
  the page is zoomed in on the phone move the phone's view as before. Swipes scroll up and down
  only.
- Unencrypted (http://) pages of sites whose https:// version has an invalid certificate, such as
  many old hobby sites, no longer fail with "ERR_BLOCKED_BY_CLIENT". Chromium tries such pages over
  https:// first; when that failed, it wanted to ask the user before going back to http://, but
  Browservice could not show that question, so the page was blocked. Browservice now shows its own
  warning page instead: it explains that the page would load unencrypted, so that others on the
  network between the server and the site could read and change it, and has a link to load it
  anyway. After the link, the site loads unencrypted until Browservice restarts. Unencrypted pages
  of other sites load as before, marked by the crossed-out padlock in the address bar.
- A download that fails on the server, for example because the server has no room left for the
  file, now shows "Download failed" on the download button for 10 seconds, and the log names the
  reason. Before, the progress bar just disappeared and nothing was downloaded.
- Docker: the example `docker-compose.yml` limited `/tmp` to 64 MB, but Chromium keeps every
  download there, so any file larger than about 60 MB failed to download. The example now allows
  1 GB (and raises `mem_limit` from 5 to 6 GB, because the files in `/tmp` use memory). Existing
  installations should make the same change in their `docker-compose.yml`.
- The mouse wheel now scrolls the page in Internet Explorer 5 and 5.5 (32-bit). These browsers
  have no wheel event, so the wheel did nothing there. The client page now lays an invisible
  layer over the view that the wheel can scroll, turns the distance it scrolls into wheel steps
  for the page, and scrolls it back once the wheel stops. Clicks go through the layer and leave
  the keyboard focus in the page, the layer shows the mouse cursor of the page, and it does not
  slow down showing the images of the view. Tested with Internet Explorer 5.5 on Windows 98;
  Internet Explorer 4, the 16-bit 5 and 6 and newer are not affected.

## 0.9.13.3 (2026-12-15)

A bug-fix release with the same CEF 158 as 0.9.13.0. The patched CEF tarballs are not attached
again: use those of 0.9.13.0.

### Fixes

- Browservice no longer crashes on sites that offer "Sign in with Google" through the browser's
  own sign-in prompt (FedCM), such as cnn.com and booking.com. When the user was not signed in to
  Google, Chromium wanted to show a failure message there and crashed the whole server, closing
  all windows; it happened mostly when two windows loaded such a site at the same time. FedCM is
  now turned off, so these sites use their normal sign-in pop-up or page instead.

## 0.9.13.2 (2026-12-12)

A bug-fix release for old and small browsers, with the same CEF 158 as 0.9.13.0. The patched
CEF tarballs are not attached again: use those of 0.9.13.0.

### Fixes

- The PS3 browser can enter addresses and text: it does not send key presses to the page, so it
  could not type into the address field or into text fields of web pages. It now gets a bar below
  the view with a text field, which the PS3 fills with its on-screen keyboard, "Go to address" and
  "Type text" buttons that use the text in the field, and "Enter" and "Backspace" buttons
  ([upstream #105](https://github.com/ttalvitie/browservice/issues/105),
  [upstream #151](https://github.com/ttalvitie/browservice/issues/151),
  [upstream #166](https://github.com/ttalvitie/browservice/issues/166)).
  After "Go to address", the button reads "Opening address..." until the page changes. (The bar
  does not use prompt() dialogs: on the PS3, prompt() always returns an empty string.)
- Phones and tablets (Android, iPhone, iPad and others) get the same bar, a little larger for
  fingers: they open their on-screen keyboard only for a visible text field, so tapping the
  address field or a text field in the view never brought it up
  ([upstream #157](https://github.com/ttalvitie/browservice/issues/157)).
- Characters outside the Basic Multilingual Plane, for example emoji, arrive in web pages
  correctly when typed; they were cut to 16 bits and became a different character.
- Opening a window that Browservice has already closed, for example after the computer was asleep
  or when the browser restores an old tab, now shows a short page that explains this and opens a
  new window in a new browser window, instead of "ERROR: Invalid window handle". Browservice closes a window when the
  browser has not been in contact with it for 30 seconds. A page that is still open shows this
  page too when it comes back, for example from a background tab that the browser paused (seen
  with Opera on Windows 98), instead of a blank or frozen view.
- Opera's Back and Forward buttons work in Browservice windows (Opera 9.5 to 12, seen with Opera
  10.63 on Windows 98): Opera showed its pages again from memory without asking the server, so
  the window could stay blank, Back left Browservice for the page before it, and a Browservice
  page that Forward brought back no longer reacted to clicks. Browservice's pages now switch Opera
  to its compatible history mode and load themselves again from the server when Opera shows them
  from memory. Opera 10 also drops Browservice's helper pages for Back and Forward from its
  history, so in Opera the Browservice page now keeps its own history entries (marked #r, #m and
  #n in its address) and tells the server when Back or Forward moves it.
- The Odyssey Web Browser on AmigaOS gets the same fix as Classilla: its window no longer keeps
  switching its scroll bars on and off, which resized the view again and again
  ([upstream #158](https://github.com/ttalvitie/browservice/issues/158), based on
  [upstream pull request #164](https://github.com/ttalvitie/browservice/pull/164), which compared
  the user agent in mixed case and so never matched).

## 0.9.13.1 (2026-12-12)

A bug-fix release with the same CEF 158 as 0.9.13.0. The patched CEF tarballs are not attached
again: use those of 0.9.13.0.

### New

- A Docker image of each release, `ghcr.io/alex-286/browservice`, for `linux/amd64` and
  `linux/arm64`. A GitHub workflow builds it from the patched CEF the release uses when a release
  is published (a release that keeps the CEF of an earlier release takes the tarball from there),
  tests that it opens a browser window, and builds the latest release again every month so that
  its Ubuntu packages get their security updates. The image of 0.9.13.0 is published too.
  See [tools/docker/README.md](tools/docker/README.md).

### Security

- The Docker image has no setuid or setgid programs any more, so no program in it can raise its
  privileges, even without `no-new-privileges`.
- The `docker-compose.yml` example in tools/docker/README.md is hardened further: a read-only image
  with `noexec` tmpfs mounts for `/tmp` and Chromium's profile, a process limit, and the port
  published only on `127.0.0.1` by default. A new security section explains the risks of running
  Browservice in a container and how to limit them.

### Fixes

- In incognito mode (without `--data-dir`), Chromium's data now goes to a folder per Chromium
  version, for example `~/.browservice/cef/chromium158` (`%APPDATA%\Browservice\cef\chromium158`
  on Windows), instead of the `cef` folder itself. Releases with different Chromium versions no
  longer read each other's data: after 0.9.13.0 had run, 0.9.12.2 crashed about half a second
  after startup. To run 0.9.12.2 again after 0.9.13.0, delete the `cef` folder once. Docker setups
  that keep the `cef` folder in a tmpfs need no change.
- If the HTTP server cannot start, for example because another program already uses the port, the
  error now names the address and explains how to choose another one with
  `--vice-opt-http-listen-addr`. It also mentions that some systems report a taken or reserved
  port as "Permission denied".
- Log and error messages of the Windows build show the source file as `src\main.cpp`, like the
  Linux build, instead of the full path of the build directory.

### Building

- The Ubuntu 22.04 smoke test installs Pillow from Ubuntu's packages. On armhf, PyPI has no Pillow
  wheel for it, and the old pip of Ubuntu 22.04 can no longer build current Pillow from source.

## 0.9.13.0 (2026-12-07)

The first release of the fork. It updates the embedded browser by 14 Chromium versions.

### Browser

- The embedded browser is now CEF 158.0.7 (Chromium 158.0.8127.108). Version 0.9.12.2 bundled
  CEF 144 (Chromium 144.0.7559.133), which no longer gets security fixes.
- The Browservice clipboard patch for Chromium was rewritten for Chromium 158, which only offers a
  callback-based clipboard interface.

### New

- An About button ("i") in the control bar opens the page `browservice://about/`. It shows the
  version of Browservice and its vice plugin, the fork and its source code link, the CEF and
  Chromium versions, and the credits. If the current tab shows a web page, the About page opens in
  a new window, just like the bookmarks page.
- `--version` and the startup log name the fork, its source code URL and the CEF version it was
  built with.

### Fixes

- Feature lists in `--chromium-args` (`enable-features`, `disable-features` and their Blink
  versions) are now added to the lists that CEF sets itself, instead of replacing them. Give one
  feature per argument, as a comma separates arguments, for example
  `--chromium-args=disable-features=A,disable-features=B`.
- Chromium's on-device AI model service no longer runs its GPU benchmark about 3 minutes after
  startup. On machines and containers without a GPU, the service crashed and left a core dump.
- Backspace in a text field that has the cursor when the page opens (for example many login forms)
  now deletes a character instead of going back to the previous page
  ([upstream #54](https://github.com/ttalvitie/browservice/issues/54)). Backspace still goes back
  (and Shift+Backspace forward) when the page does not use the key.
- If CEF fails to start, the error message now includes CEF's exit code, to help find the cause
  ([upstream #169](https://github.com/ttalvitie/browservice/issues/169)).
- Browservice builds with GCC 15 again (for example on Fedora 44): a missing `#include <cstdint>`
  was added ([upstream #175](https://github.com/ttalvitie/browservice/issues/175)).

### Known issues

- Chromium 158 no longer falls back to software WebGL by default, so WebGL content (for example 3D
  maps) does not work on servers without a GPU. To enable the fallback, at some security cost, use
  `--chromium-args=enable-unsafe-swiftshader`.

### Building

- Browservice is now compiled as C++20, which the CEF 158 headers require. CEF 158 no longer ships
  `libEGL.so` and `libGLESv2.so`, so they are no longer copied to the build output.
- The Windows build uses Visual Studio 2026, which Chromium 158 expects (CMake generator
  `Visual Studio 18 2026`, CMake 4.2 or newer).
- The patched CEF build (`tools/build_patched_cef.py`) runs on Debian 12 and has a check-only mode
  that compiles only the patched files, and a resume mode that continues an interrupted build.
- New: scripts to build and run the Linux version in WSL on Windows (`tools/wsl`), and a Docker
  image that builds Browservice from source on Ubuntu 24.04 and runs it as an unprivileged user
  (`tools/docker`).
