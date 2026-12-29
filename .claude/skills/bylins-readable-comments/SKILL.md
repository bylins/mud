---
name: bylins-readable-comments
description: Write short, plain-Russian code comments that a person understands on first read. Use whenever adding or editing comments in C++ sources, headers or tests in the Bylins MUD repo, when reviewing a diff that contains comments, or when the user calls comments unreadable, too long or AI slop.
---

# Bylins MUD — human-readable comments

**The rule: a comment is one or two short sentences in plain Russian that say what we do and why.**
Someone who knows the game but has not read this function must get it on the first read.

## Example

Bad:

```cpp
// Остался экземпляр этого аффекта (врождённый, пакет призванного, волшебство вещи) -- эффект
// никуда не делся, рассказывать про «угасло» нельзя. Истечение по таймеру проверяет то же
// (NoLiveTwinLeft).
```

Good:

```cpp
// Мы не снимаем аффекты "врождённый, то, что при призыве даётся, вещевые вещи". Поэтому "угасло" не пишем.
```

## How to write

- Say it the way you would explain it aloud to a colleague: "мы не снимаем", "игроку не пишем".
- Use game words, not internal jargon:

| Instead of | Write |
|---|---|
| экземпляр, узел | аффект |
| вещевой узел, волшебство вещи | аффект с вещи |
| пакет призванного | то, что даётся при призыве |
| материализовать | повесить на персонажа |
| тратит жребий на вещи | попадает в вещь |

- Give the reason when it is not obvious from the code. If there is nothing to add, write no comment.
- Do not retell the code, the history of the change or how it used to work.
- Do not send the reader to other functions unless the comment is useless without it.
- One thought per sentence. No chains of dashes, colons and nested brackets.
- An issue number is enough for the background: `// issue.4492: ...`.
- Keep facts the reader cannot guess: units, special values, what `true` or `nullptr` means.

Simple does not mean inaccurate: check the shortened comment against the code.

## Scope

- Applies to comments you add or change. Do not rewrite old comments elsewhere unless asked.
- When code changes, fix the comment next to it in the same edit.

## Before finishing

Reread every comment line you added:

```bash
git diff -U0 | grep -E '^\+.*(//|/\*)'
```

If a comment has to be read twice, or runs past three lines, shorten it.
