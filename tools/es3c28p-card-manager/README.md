# ES3C28P SD card manager

A small Qt 6 Windows app for FAT32 SD card images. Use it to make a new
FAT32 image, open an existing one, and change its files and folders.

The emulator uses `card.img` in its run folder. This app writes the image
file. It does not start the emulator. To use a changed card in the
ES3C28P GUI, copy the image over `card.img` (or point **Setup** at it) and
press **Reset chip** or start the firmware again.

## What it does

- **New image...**: makes an empty FAT32 image. Choose the file, the size
  (33 MiB to 1024 MiB, default 64 MiB), and the volume label (up to 11
  characters). The app writes a standard boot sector, FSInfo sector, two
  FAT copies, a root folder, and a root volume-label entry.
- **Open image...**: opens an existing FAT32 image. Only FAT32 images with
  512-byte sectors are accepted.
- **File list**: shows the current folder with Name, Type, and Size.
  Folders come first. Double-click a folder to open it. **Up** goes to
  the parent folder.
- **Add files...**: copies one or more Windows files into the current
  folder. A file that is too large or has a name that FAT does not allow
  is skipped with a message.
- **New folder**: makes a folder in the current folder.
- **Extract...**: copies the selected file or folder (with its contents)
  to a Windows folder.
- **Delete**: deletes the selected files or folders. A folder is deleted
  with all its contents. This cannot be undone.
- **Refresh**: reads the current folder again.

The info line shows the image label, total size, and free space. Names
can be long (up to 255 characters) and can use lower case, spaces, and
Unicode. Long names get a normal 8.3 short alias on disk. The app rejects
names that Windows cannot use, such as `CON`, `NUL`, and `COM1`, and names
with `:`, `*`, or `?`. Extract also skips such names in an existing image.
A FAT32 file can be up to 4 GiB - 1 byte. The image file size is checked
against the boot sector when it opens.

The image update keeps the two FAT copies and the FSInfo sector aligned
when it allocates or frees clusters. It does not shrink a folder when
files are deleted; free space is still reported correctly.

## Requirements

- Windows with MSVC 2022 64-bit (VS 2022 Build Tools) and Windows SDK.
- CMake (the VS Build Tools copy is used by the build script).
- Qt 6.8.3 for MSVC 2022 64-bit at `C:/Qt/6.8.3/msvc2022_64`.
- WSL Debian with dosfstools and mtools for the external FAT32 check.
  Install them for the current user without root:

  ```sh
  mkdir -p ~/.local/debs ~/.local/opt/dosfstools ~/.local/opt/mtools
  cd ~/.local/debs
  apt-get download dosfstools mtools
  dpkg-deb -x dosfstools_*.deb ~/.local/opt/dosfstools
  dpkg-deb -x mtools_*.deb ~/.local/opt/mtools
  ```

  The check script uses `fsck.vfat` and `mdir`/`mtype` on `PATH` if they
  exist, or the copies under `~/.local/opt`. Set `FSCK_VFAT` to use another
  `fsck.vfat` path, or `MTOOLS_DIR` to use another folder with `mdir` and
  `mtype`.

## Build

From the fork root, in Git Bash:

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/es3c28p-card-manager/build.ps1
```

The script configures CMake with the Visual Studio 17 2022 generator,
builds `Release`, runs `windeployqt` next to the exe, and runs the unit
tests. It then writes a 64 MiB check image with folders, long names,
Unicode, deleted entries and a grown folder, and runs
`check-fat32-wsl.sh` in WSL Debian. The script checks the image with
`fsck.vfat -n -v -l`, lists names with `mdir`, and reads sample files with
`mtype` to check their bytes. It stops with a non-zero exit code if a test
or the FAT32 check fails. Output:

```text
tools/es3c28p-card-manager/build/Release/es3c28p-card-manager.exe
```

`build/` is ignored by git.

## Tests

`es3c28p-card-tests.exe` runs without the emulator. It checks:

- new image boot sector, FSInfo sector, backup sectors, FAT copies, label,
  total size, free space, and the smallest allowed size;
- rejection of non-images, images that are too small, and truncated
  images;
- short and long names, 8.3 short aliases, LFN entries and their checksum,
  duplicate names, Unicode names, and invalid names;
- adding, reading, extracting, and deleting files, including a 70 KB file
  that spans many clusters;
- nested folders, recursive delete, and folder growth past one cluster;
  deleted folder slots are reused and an end marker hides old slots;
  free space returns when a grown folder is deleted;
- Windows device names are rejected, and an existing image with such a
  name cannot be extracted;
- a file larger than the free space fails without a change, and contents
  and free space persist after close and reopen.

The build script also checks a card-manager image with independent tools in
WSL Debian: `fsck.vfat` from dosfstools, and `mdir`/`mtype` from mtools.
The fsck check uses read-only mode (`-n`), lists all paths (`-l`), and
fails if fsck reports an error or a needed fix. `mdir` checks folder names,
long names, Unicode names, deleted names and the volume label. `mtype`
checks the contents of files in the root, a nested folder, and the grown
folder. To run the check alone on an image:

```sh
wsl.exe -d Debian -- bash tools/es3c28p-card-manager/check-fat32-wsl.sh \
    /mnt/c/path/to/card.img
```

## Run

Start `tools/es3c28p-card-manager/build/Release/es3c28p-card-manager.exe`.
