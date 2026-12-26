# UI consistency

Canonical source for how a screen is built so that it feels part of the app that is already there.
Colours, type, and spacing are in `icm/_rules/13-design-language.md`; the project's own components
and page shapes are in its **UI kit**, `icm/docs/ui-kit.md`, made from `icm/_templates/ui-kit.md`.
Follow the steps in order. They need no design judgement; when a step has no answer, stop and ask.

## 1. Before writing any UI

1. Read the UI kit. No kit yet: write it first, from the screens that exist, as its own change.
2. Pick the **sibling**: the existing screen whose job is closest to the new one. Open its source and
   look at a picture of it (run the app or the project's screenshot block).
3. Pick the page recipe (§3) the sibling uses. The new screen uses the same one.
4. Write down, in the plan slice or the change notes, three lines before any code:
   `Sibling: <file>` · `Recipe: <name>` · `Components: <names from the kit>`.

## 2. Choosing a component

Stop at the first line that works:

1. The kit has it: use it as it is.
2. It lacks one thing: add an optional parameter whose default leaves every present use unchanged.
3. Two or three kit components side by side do it: compose them in the screen.
4. Only then make a new one, if it is needed in two places or is a shape the app does not have. Put it
   in the shared component folder, build it from tokens, and add its row to the kit in the same change.

- One need, one component. Never a second button, row, card, dialog, sheet, switch, toast, tab,
  avatar, badge, or empty state beside the one in the kit.
- Never use a raw platform control (`<button>`, `<select>`, `Button {}`) where the kit wraps it.
- Never copy a component's code into a screen to change it.
- Icons come from the set the app uses, at the sizes the kit names. No second icon set, no emoji as an
  icon, no picture from the web.

## 3. Page recipes

A page is one of these. The kit names the components for each slot in this project.

| Recipe | From top to bottom |
|---|---|
| List | bar with title and at most 2 icon actions → optional search or segments → rows → empty state |
| Detail | bar with back, title, overflow menu → summary → groups of rows → destructive action last |
| Conversation | bar with back, avatar, name, state → messages, newest at the bottom → composer |
| Settings | bar with back and title → titled groups of rows, each with a one-line explanation |
| Dialog | question as title → one or two sentences → cancel, then the action |
| Sheet | title → choices as rows; closes by itself after a choice |

- Wide windows put a list and its detail side by side; narrow ones show one at a time with Back.
- One main action per view. Everything rare goes behind the overflow menu.
- A new top-level tab needs a line in the approved spec. Otherwise the feature belongs in a present one.

## 4. Every state is part of the screen

| State | What it shows |
|---|---|
| Empty | the kit's empty state: what is the case, and the one action that changes it |
| Loading | the page frame at once; a progress sign only after 300 ms; nothing jumps when data comes |
| Error | one sentence saying what happened and what to do; what the user typed is kept |
| Offline | what still works stays usable; what waits says that it waits |
| Disabled | visibly dimmed, and the reason stands next to it |
| Long text | one line with an ellipsis in rows, wrapping in content; tried with a 60-character name |
| Large type | tried at 200 %; nothing is cut off or overlaps |

## 5. Words

- Buttons are verbs that name the result: `Send`, `Turn on`. Not `OK`, `Submit`, `Yes`.
- The same thing has the same word everywhere. Search the locale files before writing a new string.
- Sentence case, no exclamation marks, no jargon, no error codes alone. Errors do not blame.
- Say it once: no subtitle that repeats its title, no helper text for what is obvious.

## 6. What gives a foreign screen away

Never, unless the approved spec asks for it by name:

- a colour, shadow, gradient, blur, or glow that is not a token; a tinted icon for decoration;
- a card inside a card, a border around a whole page, a divider next to a hairline;
- a hero title, centred body text, or marketing words inside an app screen;
- two filled primary buttons in one view, or a filled button in a bar;
- a new radius, font size, or gap: pick the nearest step of the scale;
- a spinner on its own page, a dialog for news (use the toast), a dialog on top of a dialog;
- hover as the only way to find something, or a target under 44 px on touch.

## 7. Before saying it is done

1. Run `python3 -I icm/_tools/check_ui.py --base <main branch>` with the token files from
   `icm/_rules/11-stack-adapters.md`. It must print `"ok": true`.
2. Take a picture of the new screen and of its sibling at the same size, in both themes, narrow and
   wide. Look at both. Compare in this order: bar height, side margins, row height, text sizes, icon
   size, corner radius, position of the main action. Each difference is fixed or explained.
3. Show every state of §4 that can occur, with the longest locale string.
4. Reach and use every control by keyboard (or D-pad), and read its name with the accessibility tree.
5. Put the pictures' paths and the three lines of §1 in the change notes. A UI change without pictures
   is not verified; say so instead of claiming it.

## Applies to

Every change a person can see. Routed from `AGENTS.md`.
