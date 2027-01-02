# Spark Vault user manual {#start pdm}

Spark Vault keeps your design files in one place. A **vault** holds every version of every file, with who changed it, when and why, and makes sure that two people never change the same file at the same time.

It opens parts, assemblies and drawings in Spark Designer, and work instructions in {instructor}. You can also keep any other file in it, such as a PDF.

![The window of Spark Vault with the folders of a vault at the left, its files in the middle, and the details and the preview of the selected file below them.](images/vault-window.png)

New here? [Install the program](#install), then [set up a vault](#pdm-set-up), and see [how a day with it goes](#daily-work).

**Find help while you work:** rest the mouse on a button to see what it does, then click **Open in the manual** for more. **F1** opens this manual, at the command whose description is showing. The search field above the contents finds any word in it. The manual is part of the program and needs no internet connection.

Spark Designer has the same vault in its **Spark Vault** tab. Some pictures and videos in this manual show the windows there. They look the same in Spark Vault.

## First steps

### Install and start Spark Vault {#install}

Spark Vault has downloads of its own. Their names start with `Spark-Vault`. See [what your computer needs](#computer) first.

**On Windows 10 or 11:** open the file that ends in `-setup.exe` and follow the steps. It needs no administrator rights. If Windows shows "Windows protected your PC", choose **More info** and then **Run anyway**. This appears because the program is not signed. Then start Spark Vault from the Start menu.

**On Linux:** it needs Ubuntu 24.04 or a system at least as new. Open a terminal in the folder of the download, run the line for your system, then start Spark Vault from the menu.

- **Ubuntu, Debian and Linux Mint:** `sudo apt install ./` and the name of the `.deb` file
- **Fedora, Red Hat 10 and its relatives:** `sudo dnf install --nogpgcheck ./` and the name of the `.rpm` file
- **openSUSE:** `sudo zypper install --allow-unsigned-rpm ./` and the name of the `.rpm` file
- **Arch Linux and Manjaro:** `sudo pacman -U ./` and the name of the `.pkg.tar.zst` file
- **Others:** allow the `.AppImage` file to run as a program in its properties, then open it. It runs without installing.

**On an Android tablet or phone:** open the `.apk` file and allow the installation. It needs 64-bit Android 9 or newer. Install Spark Designer too, because it shows the files.

There is no app for Mac, iPhone or iPad. Their users can [open the vault in a web browser](#pdm-browser).

A newer version replaces the installed one, and your vault, copies and settings stay.

### What your computer needs {#computer}

Spark Vault needs much less than Spark Designer. The systems in this table are fixed by how it is made. The processor, memory and storage are estimates, based on the measurements below.

| | Minimum | Recommended |
| --- | --- | --- |
| System, 64-bit | Windows 10 or Ubuntu 24.04 | Windows 11 |
| Processor | 2 cores | 4 cores |
| Memory | 4 GB | 8 GB |
| Graphics | Any, no graphics card needed | The same |
| Storage | 1 GB free, and room for your copies of the files | SSD |

**If Spark Designer is on the same computer,** its needs count: at least 4 cores and 8 GB of memory, and more for large assemblies. Its manual has the details. Spark Vault opens your models there.

**The computer that keeps a vault** needs room for every version of every file, and should have an SSD. The server itself needs little memory.

**An Android tablet or phone** needs 64-bit Android 9 or newer with OpenGL ES 3.0. Nothing was measured on one.

**Measured numbers.** These were measured on Ubuntu 24.04 with 4 cores of a server processor (Xeon, 2.1 GHz), 16 GB of memory and no graphics card. The vault was on a server on the same computer.

| What was done | Time | Most memory |
| --- | --- | --- |
| Start, without a vault | | 108 MB |
| Open a folder with 1,000 files, in a vault with 10,000 | 0.3 s | 130 MB |
| Scroll through these files, with their small pictures | | 386 MB |
| [What Changed](#pdmWhatChangedButton) for an assembly with 100 different parts | 2.6 s | 441 MB |
| The same with 1,000 different parts | 26 s | 1.1 GB |
| The server, with these 10,000 files | | 39 MB |

With only 2 of the 4 cores, the assembly with 1,000 parts took 30 seconds, and the other times were about the same. On Linux, the installed program takes about 340 MB of storage.

The parts were small and simple, so real models take longer and need more memory and storage. Except for the start, a test program with the same window did the measuring. Windows, a vault in Google Drive, and computers with less memory were not measured.

### Find your way around {#window}

- **The buttons at the top** are on two tabs. **Spark Vault** has everything for the files, and **View** has the colors, the programs and the help.
- **At the left** are the folders of the vault. **Checked Out** lists what everyone is working on, and below it are your saved searches.
- **In the middle** are the files, with their state and who has them checked out. Click a column to sort by it. **Pictures** beside the search field turns the small pictures on or off. The search field looks in names, comments and properties. [Find](#pdmFindButton) looks for more than words.
- **Below the files** are the details of the selected one: its properties, versions, the parts it uses, the assemblies it is used in, its history, and its [work instructions](#work-instructions).
- **At the lower right** is a preview, also of guides such as PDF files, web pages and instructions. Rest the pointer on another file in the list to see that one instead. Drag the left edge of the preview to make it larger.

A button that is gray does not fit what is selected, or you may not use it. [Users](#pdmUsersButton) says who may do what.

### A day with Spark Vault {#daily-work}

You never work in the vault itself. Spark Vault puts copies of the files into a folder on your computer, and stores them as new versions when you check them in.

1. Start Spark Vault. It connects to the last vault by itself.
2. Select a file and click [Check Out](#pdmCheckOutButton). It is now reserved for you, and others see your name beside it.
3. Double-click the file. It opens in Spark Designer or {instructor}.
4. Change it there, save it and close it.
5. Click [Check In](#pdmCheckInButton) in Spark Vault and write what is new. The vault now has one more version, and others can change the file again.

**Save and close first:** Spark Vault cannot see changes that are not saved yet in the window of another program. A file that you opened without checking it out is read-only, so save changes to it under another name.

**New files** come into the vault with [Add Files](#pdmAddFilesButton). The parts of an assembly come along by themselves. After that, work on the copy in the vault's folder, not on the file that you started from.

**If something went wrong:** [Undo Check-Out](#pdmUndoCheckOutButton) drops your changes, [Get Version](#pdmGetVersionButton) brings an older version to your computer, and [Roll Back](#pdmRollBackButton) makes an older version the newest one again.

### Which program opens a file {#programs}

| File | Opens in |
| --- | --- |
| Drawings, and models for 3D printing such as STL | Spark Designer |
| Work instructions (`.winst`) | {instructor} |
| Buildings of other programs (`.ifc`) | Spark Build. If only Spark Designer is installed, there |
| Parts, assemblies, presentations, and STEP, IGES and BREP files | Spark Designer. If only {instructor} is installed, there |
| All others | Spark Vault shows the folder with the copy. It never starts such a file, because it could be a harmful program |

**Open in Spark Designer**, **Open in Spark Build** and **Open in {instructor}** choose the program for one file.

**If a program is not found,** Spark Vault asks where it is and remembers the answer. The **View** tab changes it later.

{include openInSpark3dButton openInSparkBuildButton openInInstructorButton}

{include work-instructions}

![The tab Instructions below the files, with two work instructions for the selected assembly. One was made from an older version, which is bold.](images/vault-instructions.png)

### Spark Vault and Spark Designer on the same computer {#spark-vault-app}

The **Spark Vault** tab in Spark Designer works with the same vaults. Both programs use the same connection and the same folder with copies. A file that you check out in one of them is checked out in the other too.

Only Spark Designer can put the open document into the vault, place a part from it into the open assembly, and share the 3D view with a link.

## Set up a vault

{include pdm-set-up pdm-drive pdm-drive-rules pdm-set-up-desktop pdm-add-people pdm-connect-desktop}

## Tablets, phones and web browsers

### Use the vault on a tablet {#pdm-tablet}

A Windows tablet has the whole program, as on a computer. An Android tablet connects to a vault in Google Drive or on a server. It cannot keep a vault itself.

1. For a server, put the tablet into the same network, for example the same Wi-Fi. For Google Drive, see [Use a vault in Google Drive on Android](#pdm-drive-android).
2. Open Spark Vault and tap **Connect**.
3. For a server, type the number of the computer with the vault, such as `192.168.1.20`, then your user name and password. [Add the people who may use it](#pdm-add-people) says where to find the number.
4. The first time, compare the fingerprint with the one under **Server Info** on the computer with the vault, and tap **Trust This Server**.

**To work on a part:** tap it, then **Check Out**, then **Open**. Change it in Spark Designer and save it. Go back to Spark Vault, then tap the part and **Check In**.

**An assembly** goes to Spark Designer as a copy with all its parts, to look at. To change it, open the vault inside Spark Designer.

**More** has the other commands, such as **Release**, **Get Version** and **Server Info**, and at its end the colors, this manual and [About Spark Vault](#vaultAboutButton).

The copies are inside the app. Removing the app deletes them, so check your work in first. There is no Android app of {instructor} yet.

### Look at the vault on a phone {#pdm-phone}

A phone shows models and drawings from the vault. It cannot check files out or change them. An administrator can give the user the role **View and get files** under [Users](#pdmUsersButton).

1. Open Spark Vault. For Google Drive, go on with [Use a vault in Google Drive on Android](#pdm-drive-android).
2. For a server, put the phone into the same Wi-Fi or connect it through your VPN. Type the number of the computer with the vault, such as `192.168.1.20`, then your user name and password, and tap **Connect**.
3. The first time, compare the fingerprint and tap **Trust This Server**.
4. Tap a folder to open it, or type a name into the search field. Tap a model or a drawing to see it in Spark Designer. The parts of an assembly come with it.

The phone does not store your password, so it asks again after each start. The question mark at the top right opens this manual and About Spark Vault.

{include pdm-drive-android pdm-browser}

## Look after the vault

{include pdm-keep-running pdm-backup pdm-restore pdm-business}

## States and versions

{include pdm-states}

## All commands

### Vault

{include pdmConnectButton pdmUsersButton pdmServerInfoButton pdmStorageButton}

### Add and work

{include pdmAddFilesButton pdmNewFolderButton pdmCheckOutButton pdmCheckInButton pdmUndoCheckOutButton pdmGetLatestButton pdmGetVersionButton pdmBranchesButton}

### Use

{include pdmOpenButton pdmPartsListButton pdmWhereUsedButton pdmPartVersionsButton pdmManufacturingButton pdmItemsButton pdmWhatChangedButton}

### Release

{include pdmReleaseButton pdmNewRevisionButton pdmToReviewButton pdmToWorkButton pdmObsoleteButton pdmOrdersButton pdmCommentsButton pdmWaitingButton pdmOwnStateButton pdmProductionButton}

### Share

{include pdmSharedViewsButton pdmMailButton}

### Find

{include pdmFindButton pdmSameShapeButton pdmEditPropertiesButton}

### Manage

{include pdmCopyDesignButton pdmRenameButton pdmMoveButton pdmRefreshButton pdmDeleteButton pdmRestoreButton pdmRollBackButton pdmVaultSettingsButton pdmFolderRightsButton pdmArchiveButton}

### View and help

#### Light {#lightThemeButton icon=light-theme}

Shows Spark Vault in light colors.

Spark Vault remembers the choice. Spark Designer on the same computer has the same colors after its next start.

#### Dark {#darkThemeButton icon=dark-theme}

Shows Spark Vault in dark colors, which are easier on the eyes in a dark room.

Spark Vault remembers the choice. Spark Designer on the same computer has the same colors after its next start.

#### Blueprint {#blueprintThemeButton icon=blueprint-theme}

Shows Spark Vault in the blue of old blueprints.

Spark Vault remembers the choice. Spark Designer on the same computer has the same colors after its next start.

#### More {#pdmTouchMore icon=pdm-server-info}

Opens the other commands on a tablet, such as Release, Get Version and Server Info, and the colors and the help.

{include vaultDarkButton chooseSpark3dButton chooseSparkBuildButton chooseInstructorButton}

#### Manual {#vaultManualButton icon=help}

Opens this manual in its own window. It is part of the program and needs no internet connection.

On a computer, it is on the **View** tab. On a tablet, tap **More**. On a phone, tap the question mark at the top right.

#### About Spark Vault {#vaultAboutButton icon=about}

Shows the version and date of Spark Vault, its license, and the open source software in it.

Each entry has a link to the website of the project, and the table of all packages has the text of each license. On a computer, it is on the **View** tab. On a tablet, tap **More**. On a phone, tap the question mark at the top right.

## When something does not work

{include pdm-problems}

### Other questions {#questions}

| What you see | What to do |
| --- | --- |
| A program was not found | Install Spark Designer or {instructor}, or show Spark Vault where it is on the **View** tab |
| The file opens, but cannot be saved | It is not checked out. Save it under another name, or close it, click [Check Out](#pdmCheckOutButton) and open it again |
| Someone else has the file checked out | Their name is in the list. Ask them to check it in. An administrator can use [Undo Check-Out](#pdmUndoCheckOutButton) for them, which drops their changes |
| An older version refuses to open a vault in Google Drive | Someone used a new function in it. Install the same version of Spark Designer and Spark Vault on all devices |
| A file is missing | Look under **Deleted Files** at the left, and click [Restore](#pdmRestoreButton) |
