# Writing style

The pages of the website follow ASD-STE100, Simplified Technical English. This page says how we apply it. It is for
people who write or change a page in `docs/`.

STE is a specification of the AeroSpace and Defence Industries Association of Europe. It gives writing rules and a
dictionary of permitted words. The project does not copy the specification here. Get the current issue from
[asd-ste100.org](https://www.asd-ste100.org/) and keep it open while you write.

## Which pages

The rules apply to each page that `tools/docs/site_layout.json` publishes (the entries that have an address). A page
that is on GitHub only does not have to follow them, but the same rules make it easier to read.

These parts of a page are not prose, and the rules do not apply to them:

- Headings.
- Code blocks and inline code.
- Link targets.
- The front matter, except `description` and `title_tag`.
- Text that the program shows. A page quotes a menu item, a button or a message exactly as the program shows it.

## The rules a script checks

`python3 tools/ci/check_ste.py` tests these rules. CI runs it on every change to the documentation. Run it with
`--files` and the name of your page to check one page.

- A sentence has 25 words or fewer. A step (an item of a numbered list) has 20 words or fewer.
- A paragraph has 6 sentences or fewer.
- Do not use contractions.
- Do not use the progressive tense ("is running") or the perfect tense ("has finished").
- Do not use would, could, might, should, shall or may. Use must, can, will, or an `if` clause.
- Do not use e.g., i.e., etc., vs, via or and/or.
- Do not use the words that the script lists in `AVOID`, such as ensure, begin and prior to.

The script has a short list of exceptions in `tools/docs/ste_exceptions.json`. An exception is for text that must stay
as it is, such as a message that the program shows. It does not apply to sentence length or paragraph length.
An exception that matches nothing is an error.

## The rules a person checks

The script cannot test these rules. The person who writes the page and the person who reviews it follow them.

1. Use only the words of the STE dictionary, each with the meaning and the part of speech that the dictionary gives.
2. Use the same word for the same thing every time. Do not change the word for variety.
3. Use the active voice. In a step, always use the active voice.
4. Write one instruction in each step. Start the step with a verb in the imperative.
5. Write one topic in each paragraph. Put the most important sentence first.
6. Use the articles a, an and the. Keep the word "that" in a relative clause.
7. Do not use an -ing word as a noun or as a verb. Technical names such as "Settings" are an exception.
8. Do not write a noun cluster of more than three words.
9. Use a verb and not a noun that comes from a verb. Write "check the file", not "do a check of the file".
10. Do not use idioms, slang, humour or figures of speech.
11. Write numbers as numerals. Put a space between the number and the unit.
12. Put a warning or a caution before the step that it applies to.
13. Use a list for items that are in parallel.

## How this project differs from the specification

- **Spelling.** The pages use Australian English: colour, behaviour, organisation. `licence` is the noun and `license`
  is the verb. This rule comes from the owner and comes before the spelling of the dictionary.
- **Names.** The names of the program, its menus, its options and its commands stay as they are, even if the name is
  not a word of the dictionary. A name is a technical name in STE.
- **Plain copy.** The pages are written for engineers. They state facts. They do not sell. Read
  [Quality and trust](quality.md) for the claims that the project makes, and the claims that it does not make.

## When you change a page

1. Write the change in plain short sentences.
2. Run `python3 tools/ci/check_ste.py --files <page>`.
3. Run `python3 tools/ci/check_claims.py`.
4. Read the page once for the rules in the section above that a script cannot check.
5. If the check reports text that must stay (a message that the program shows), add an entry to
   `tools/docs/ste_exceptions.json` with the reason. Do not add an entry for a sentence that is too long.
