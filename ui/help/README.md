# ui/help

The user manual, and the help pop-ups that lead to it. The desktop and the tablet share both. Nothing here needs the internet.

`manual/manual.md` is the only source. It is compiled into the program, and holds:

- the text of the manual window
- the description in the pop-up of every icon: the first paragraph of its section

## Adding a command

Give it a section, with the names that lead there in braces:

```
#### Fillet {#filletButton model.fillet edit.fillet icon=fillet}

Rounds one or more edges.

1. Select the edges.
```

- The first name after `#` is the section's own name. The others are the object names of buttons and actions, and the ids of commands in the registry, that show the same help.
- The first paragraph is the pop-up. Keep it to 160 characters.
- Leave shortcuts out: they are added from the command registry.
- On the tablet, a button that isn't a registry command takes its section from the `helpId` property of `IconButton`.

`tests/help_tests.cpp` fails when a button or a command has no section, when a link or a picture leads nowhere, or when a description is too long.

## How the pop-up works

- **Desktop:** `HelpPopup::Install(window)` replaces the tooltips of the window. The pop-up stays open for a moment after the mouse leaves the icon, and for as long as the mouse is on it, so that its link can be clicked. F1 opens the section of the icon under the mouse.
- **Tablet:** press and hold an icon, or rest a mouse or pen on it. A hold does not run the command.
- A button that is turned off can say why with the `helpNote` property (`kHelpNote`).
