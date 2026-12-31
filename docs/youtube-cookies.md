# YouTube cookies for Fireplace

YouTube sometimes blocks downloads with the message *Sign in to confirm you’re not a bot*. Fireplace then waits and tries again.
If this happens often, you can give Fireplace the cookies of a YouTube login. This manual shows how.

You don’t need cookies if downloads work, or if a block goes away by itself.
[When YouTube blocks downloads](features.md#youtube-blocks) explains what Fireplace does without them.

- [Before you start](#before-you-start)
- [1. Export the cookies](#export)
- [2. Copy the file to the fireplace](#copy)
- [3. Check it](#check)
- [What the messages mean](#messages)
- [How it works](#how-it-works)
- [Renew or remove the cookies](#renew)

## Before you start

A cookie is a small text that a website stores in your browser. After you log in to YouTube, some cookies prove that you are logged in.
With a copy of them, yt-dlp can download as that account, without knowing your password.

- **Use a spare Google account, not your own.** YouTube can block an account that is used with yt-dlp, for some time or forever.
- **Treat the file like a password.** Whoever has it can use the account. Don’t send it by e-mail or chat, and don’t put it in a shared folder.
- **Install yt-dlp in Fireplace first**, on the yt-dlp downloads card of the remote. This also creates the folder for the file.
- You need a computer with Chrome or Firefox. It doesn’t have to be the fireplace computer.

<a id="export"></a>
## 1. Export the cookies

YouTube often replaces the cookies of a login while a YouTube page is open in the browser. The exported copy then stops working. So use a private window,
export the cookies and never open that login again.

1. Install an extension that exports cookies. The [yt-dlp FAQ](https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp) names these two:
   - Chrome: [Get cookies.txt LOCALLY](https://chrome.google.com/webstore/detail/get-cookiestxt-locally/cclelndahbckbenkjhflpdbgdldlbecc).
     An older extension called *Get cookies.txt*, without *LOCALLY*, was reported as malware. Remove it if you have it.
   - Firefox: [cookies.txt](https://addons.mozilla.org/en-US/firefox/addon/cookies-txt/)
2. Allow the extension in private windows. You find this in the browser’s settings for the extension.
3. Close all private windows, then open a new one.
4. Go to `https://www.youtube.com` and log in with the spare account.
5. In the **same tab**, open `https://www.youtube.com/robots.txt`. This page shows only text and leaves the cookies alone. Keep no other private tab open.
6. Use the extension to export the cookies of this site. If it asks for a format, choose **Netscape**. JSON doesn’t work.
7. Close the private window. **Don’t log out**, because that makes the cookies invalid.

Don’t open the file in a text editor to save it again. The fields are separated by tabs, and some editors change them to spaces.

<a id="copy"></a>
## 2. Copy the file to the fireplace

The file must have exactly this name and place, in the home folder of the user that runs Fireplace:

```text
~/.fireplace/yt-dlp/cookies.txt
```

In the commands below, replace `~/Downloads/cookies.txt` with the name of your exported file. It is often longer, such as `www.youtube.com_cookies.txt`.

**Fireplace runs on this computer:** move the file in a terminal.

```sh
mv ~/Downloads/cookies.txt ~/.fireplace/yt-dlp/cookies.txt
```

On a Mac you can also use the Finder. Press **Cmd+Shift+G**, enter `~/.fireplace/yt-dlp`, move the file there and rename it to `cookies.txt`.

**Fireplace runs on a Raspberry Pi or another computer:** copy the file with `scp`, then delete it on your computer. SSH must be turned on at the Pi.
Replace `pi` with the user that runs Fireplace, and `raspberrypi.local` with the address of the Pi.

```sh
scp ~/Downloads/cookies.txt pi@raspberrypi.local:.fireplace/yt-dlp/cookies.txt
rm ~/Downloads/cookies.txt
```

You can’t upload the file in the remote. The remote has no HTTPS, so others in the network could read the file on its way.

<a id="check"></a>
## 3. Check it

Open the yt-dlp downloads card in the remote and tap **Check again**. You don’t need to restart Fireplace. The card should now say:

> YouTube cookies — used only when YouTube blocks a download without them.

This means that the file contains a login that hasn’t expired. Fireplace doesn’t ask YouTube at this point. Whether YouTube accepts the login shows
at the next block. If a download is waiting for YouTube right now, tap **Try now** next to it.

<a id="messages"></a>
## What the messages mean

| The card says | What to do |
| --- | --- |
| Nothing about YouTube cookies | There is no file. Check its name and folder, and that it is the home folder of the right user. |
| used only when YouTube blocks a download without them | Nothing. Everything is ready. |
| the file contains no YouTube login | You weren’t logged in, exported another site, or the format is wrong. [Export](#export) again as **Netscape**. |
| expired | The login in the file is too old. [Export](#export) again. |
| YouTube no longer accepts them | YouTube has ended the login or replaced its cookies. [Export](#export) again, from a new private window. |
| Fireplace can’t read … | The file belongs to another user, or it is a link or a folder. Copy the file itself, as the user that runs Fireplace. |

If the cookies are fine and YouTube still blocks downloads, wait until the next day. Turn off a VPN, and install Deno if the card says that it is missing.
More tries make it worse.

<a id="how-it-works"></a>
## How it works

1. Fireplace first tries every YouTube download **without** cookies. This way the account is used as little as possible.
2. If YouTube blocks the download, Fireplace reads `cookies.txt` and repeats the same download at once, this time with the cookies.
3. For the next 6 hours, YouTube downloads use the cookies from the start. Then Fireplace tries without them again. A restart also ends the 6 hours.
4. If YouTube blocks the download in spite of the cookies, all YouTube downloads wait. Fireplace tries again after 15 minutes, 1 hour and 4 hours. Then they fail.
5. If YouTube no longer accepts the login, the card says so, and Fireplace stops using this file. It tries again when you replace the file.

What happens with the file:

- yt-dlp gets a **temporary copy** with only the cookies of YouTube. Cookies of other sites in your file are left out. The copy is deleted after the download.
- Fireplace never changes the content of your file. If other users of the computer could read it, Fireplace makes it readable only for you.
- The remote shows whether the cookies work, but never the cookies themselves. **Show output** says when a download was repeated with cookies.
- Cookies are only used for YouTube, never for downloads from other sites.

<a id="renew"></a>
## Renew or remove the cookies

**Renew:** when the card asks for it, export the cookies again and replace the file. Nobody can say how long a login lasts. YouTube decides that.

**Remove:** delete the file on the fireplace computer. Fireplace then downloads without a login again.

```sh
rm ~/.fireplace/yt-dlp/cookies.txt
```

**If somebody else may have the file:** deleting it is not enough. Sign out all devices in the security settings of the Google account and change its password.
The old cookies then stop working.
