# Building the image

`./build-iso.sh` does everything. On a 16-core desktop with fast internet, it took under four minutes.

## What you need

- CachyOS or Argonix, on an x86_64 computer. Plain Arch lacks the CachyOS packages the image is made of.
- `sudo pacman -S --needed base-devel git bubblewrap librsvg`
- About 20 GB of room.
- An account that may make namespaces, which is usual. The script says so if yours may not.

`./build-iso.sh quick` packs less tightly: ready a little sooner, and a little larger.

## The steps

| Step | Script | What it does |
|---|---|---|
| 1 | `scripts/fetch.sh` | gets the pinned upstream sources into `upstream/` |
| 2 | `scripts/deps.sh` | gets the build tools, checks their signatures, unpacks them into `build/deps` |
| 3 | `scripts/prepare.sh` | makes `build/src`: upstream with `patches/` on top |
| 4 | `scripts/build.sh` | compiles everything, logs in `build/ninja.log` and `build/rust.log` |
| 5 | `scripts/stage.sh` | adds icons, fonts and wallpapers, in `build/stage` |
| 6 | `scripts/package.sh` | makes signed packages, in `build/packages` |
| 7 | | checks the signatures |
| 8 | `scripts/iso.sh` | makes the image, in `build/iso` |

Each step writes `build/step-N.log`. Stop whenever you like: a new run keeps what is finished.

## Your own key

Packages have to be signed. The first run makes a key for you in `build/signing`, and systems installed from your image trust
it. Keep that folder private, and keep it if you want to make updates for those systems. Never put it online.

## Updates

Settings > Software Update brings the updates of CachyOS and Arch. There is no public source for Argonix's own packages yet:
get the newer source and build again.

```sh
git pull
git -C upstream/PureDarwin worktree remove --force ../../build/src   # this throws away changes of your own in build/src
./build-iso.sh
```

The new packages are in `build/packages`, `sudo pacman -U build/packages/*.pkg.tar.zst` puts them onto a system made from your image.

## When a step fails

- **A download fails:** run it again, mirrors have bad moments.
- **"BAD SIGNATURE":** a file arrived damaged. Remove the one it names from `build/pkgcache` and run it again.
- **Anything else:** open an issue with the last lines of the step's log. Look over it first, it can hold your user name.

## Trying the image

`scripts/try-iso.sh` starts it in a virtual machine. The live user's password is `password`.
