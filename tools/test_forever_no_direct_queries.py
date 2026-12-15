#!/usr/bin/env python3
"""No module query may bypass the world-database schema guard (ForeverCore port, slice 5 review fix N5, item 1).

On ForeverCore a query that names a missing table or column ABORTS THE SERVER after about ten seconds (MySQLConnection.cpp: ER_NO_SUCH_TABLE /
ER_BAD_FIELD_ERROR). Every module query therefore goes through `WorldQueryCompat` (forever/src/host/TbWorldQueryHelpers.h), which asks information_schema first.
This test greps forever/src and the S5 loader files for a direct Query / PQuery / Execute call on a database object and fails on any outside the guard's own
implementation (and the one documented legacy exception below).

The second half guards the other way a module statement can abort the server: a synchronous commit of a statement the core prepares for the
asynchronous connections only. `DatabaseWorkerPool::DirectCommitTransaction` runs the transaction on a free synchronous connection, and
`MySQLConnection::Execute` asserts on `m_mStmt` when that connection has no prepared statement for the index (the core prepares
CHAR_DEL_ITEM_INSTANCE and CHAR_DEL_CHAR_INVENTORY_BY_ITEM with CONNECTION_ASYNC). The sets are read from the pinned core, so a core change that
moves a statement to the synchronous connection is seen too.
"""
import os
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

SCANNED = list((ROOT / "forever" / "src").rglob("*.cpp")) + list((ROOT / "forever" / "src").rglob("*.h")) + [
    ROOT / "ai" / "playerbot" / "DungeonPlanMgr.cpp",
    ROOT / "ai" / "playerbot" / "BossTacticsMgr.cpp",
]

# A direct call on a core database pool: WorldDatabase.Query(...), CharacterDatabase.PQuery(...), LoginDatabase.Execute(...) ...
DIRECT = re.compile(r"\b(?:World|Character|Login|Hotfix)Database\s*(?:\.|->)\s*"
                    r"(?:Query|PQuery|AsyncQuery|AsyncPQuery|Execute|PExecute|DirectExecute|DirectPExecute|GetPreparedStatement)\b")

# The guard's own implementation: the schema probe and the guarded query itself (two calls, nothing else).
GUARD_FILE = "forever/src/host/TbWorldQueryHelpers.h"
# The native home of the same guard (forever/src/host/TbSqlNames.h): the probe and the guarded world query, two calls.
NATIVE_GUARD_FILE = "forever/src/host/TbSqlNames.h"
NATIVE_GUARD_CALLS = 2
GUARD_CALLS = 2
# The other place: the character-database shims of the unported-feature layer, `CharacterPQueryCompat` (a read) and `SaveSummonedPetNumberCompat` (the
# `characters.summonedPetNumber` write the pet host makes). Both serve the legacy engine's character database (core tables that always exist), not a plan
# or module table, and are outside slice 5; the count is named here so it cannot grow unnoticed.
LEGACY_EXCEPTION = {"forever/src/host/TbUnported.h": 2}
# The characters-database guard of the commander binding store (package P2, forever/docs/CMD-P2-NOTES.md). ForeverCore's abort rule covers every pool,
# so the store asks information_schema the same way on the characters database; its raw calls are the probe, one guarded SELECT, one guarded
# synchronous statement and one queued statement, and the one information_schema size read of the pool health panel. The auction-house buyout
# journal and its settlement evidence go through the same helpers, so they add none. The stores themselves make none, and
# forever/tools/test_cmd_p2_wiring.py pins where every one of them stands.
CHAR_GUARD_FILE = "forever/src/host/TbCharStore.h"
CHAR_GUARD_CALLS = 5
# W0-A + surnames: the core's own prepared statements for the realm's character count (LOGIN_REP_REALM_CHARACTERS)
# and character surname (CHAR_UPD_CHAR_SURNAME), both core tables the server cannot run without, appended to the
# transactions in BotMgr exactly as CharacterHandler.cpp does. Two calls, in forever/src/TbBotMgr.cpp.
REALM_COUNT_FILE = "forever/src/TbBotMgr.cpp"
REALM_COUNT_CALLS = 2
# The travel slice's saver (W4-A1): its probe is WorldSchemaHasCompat (the S5 guard) for the three node tables, and the one raw
# statement is the one-way write that follows a passing probe; the second creates the three empty tables before the first-start
# generation (CREATE TABLE IF NOT EXISTS, only with AiPlayerbot.GenerateTravelNodes on). The pair is forever/src/host/TbTravelNodeHelpers.h.
TRAVEL_SAVE_FILE = "forever/src/host/TbTravelNodeHelpers.h"
TRAVEL_SAVE_CALLS = 2
# The same node store in its native home (`forever/src/host/travel/TbTravelNodeCore.h`), which the loader and the saver call: the three reads go
# through NodeQuery (WorldQueryCompat), and the two raw calls are the same guarded pair as the compat twin above, the saver's write statement
# (NodeExecute, only reached after the passing WorldSchemaHasCompat probe of NodeStoreWritable) and the first-start CREATE TABLE IF NOT EXISTS.
TRAVEL_NODE_FILE = "forever/src/host/travel/TbTravelNodeCore.h"
TRAVEL_NODE_CALLS = 2
# The module's one world write: it runs only after the same schema check the reads use.
WORLD_WRITE_FILE = "forever/src/host/TbWorldWrite.h"
WORLD_WRITE_CALLS = 1


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def direct_calls(text: str):
    return [text.count("\n", 0, m.start()) + 1 for m in DIRECT.finditer(strip_comments(text))]


class NoDirectQueries(unittest.TestCase):
    def test_scanner_finds_what_it_should(self):
        # the scanner itself is not vacuous
        self.assertEqual(direct_calls("auto r = WorldDatabase.Query(sql);"), [1])
        self.assertEqual(direct_calls("x;\nCharacterDatabase . PQuery(\"a\");"), [2])
        self.assertEqual(direct_calls("LoginDatabase->Execute(stmt);"), [1])
        self.assertEqual(direct_calls("// WorldDatabase.Query(sql)\n/* CharacterDatabase.Execute(x) */"), [])
        self.assertEqual(direct_calls("WorldDatabase.EscapeString(plan); auto t = CharacterDatabase.BeginTransaction();"), [])

    def test_scanned_files_exist(self):
        names = {str(p.relative_to(ROOT)) for p in SCANNED}
        for must in ("forever/src/host/run/TbPlanUnits.cpp", "forever/src/host/run/TbPlanCommands.cpp", GUARD_FILE, CHAR_GUARD_FILE,
                     "ai/playerbot/DungeonPlanMgr.cpp", "ai/playerbot/BossTacticsMgr.cpp"):
            self.assertIn(must, names)

    def test_no_query_bypasses_the_guard(self):
        found = {}
        for path in SCANNED:
            lines = direct_calls(path.read_text(encoding="utf-8", errors="replace"))
            if lines:
                found[str(path.relative_to(ROOT))] = lines
        allowed = dict(LEGACY_EXCEPTION)
        allowed[GUARD_FILE] = GUARD_CALLS
        allowed[NATIVE_GUARD_FILE] = NATIVE_GUARD_CALLS
        allowed[CHAR_GUARD_FILE] = CHAR_GUARD_CALLS
        # Registration schema probe, candidate count and guarded read.
        allowed["forever/src/host/TbPoolAuth.h"] = 3
        allowed[REALM_COUNT_FILE] = REALM_COUNT_CALLS
        allowed[TRAVEL_SAVE_FILE] = TRAVEL_SAVE_CALLS
        allowed[TRAVEL_NODE_FILE] = TRAVEL_NODE_CALLS
        allowed[WORLD_WRITE_FILE] = WORLD_WRITE_CALLS
        for name, lines in sorted(found.items()):
            self.assertIn(name, allowed, f"{name}:{lines}: a direct database query: route it through WorldQueryCompat (the schema guard)")
            self.assertEqual(len(lines), allowed[name], f"{name}: {len(lines)} direct calls at lines {lines}, expected {allowed[name]}")
        for name, count in allowed.items():
            self.assertEqual(len(found.get(name, [])), count, f"{name}: the allowed direct calls changed (expected {count})")

    def test_the_plan_readers_use_the_guard(self):
        for name in ("forever/src/host/run/TbPlanUnits.cpp", "forever/src/host/run/TbPlanCommands.cpp", "ai/playerbot/DungeonPlanMgr.cpp",
                     "ai/playerbot/BossTacticsMgr.cpp"):
            text = strip_comments((ROOT / name).read_text())
            self.assertTrue("WorldQueryCompat(" in text or "TbSqlNames::Query(" in text, name)
            self.assertNotRegex(text, r"\bWorldDatabase\s*\.\s*(?:Query|PQuery)", name)

    def test_the_guard_validates_names_in_the_where_clause_too(self):
        text = (ROOT / GUARD_FILE).read_text()
        self.assertIn("TbSqlNames::SelectNames(text, table, columns)", text)
        self.assertIn("bool* schemaMissing", text)
        native = (ROOT / NATIVE_GUARD_FILE).read_text()
        self.assertIn("inline QueryResult Query(char const* sql, bool* schemaMissing = nullptr)", native)


# ----------------------------------------------------------------------------------------------------------------
# The synchronous-commit half (see the module docstring). Every statement the module prepares belongs to one of these
# pools; the pin decides which ones exist on the synchronous connection.
PIN = (ROOT / "forever" / "PINNED_CORE").read_text().strip()
CORE_DATABASE_SOURCES = tuple(f"database/Database/Implementation/{name}Database.cpp"
                              for name in ("Character", "World", "Login", "Hotfix"))
PREPARE_STATEMENT = re.compile(r"PrepareStatement\(\s*(\w+)\s*,[^;]*?CONNECTION_(ASYNC|SYNCH|BOTH)\s*\)\s*;", re.S)

# A direct (synchronous) commit runs its transaction on a free synchronous connection. Only these three sites commit
# directly, and every statement in them is raw text (the ai_playerbot_db_store save; the travel-node tables created
# and saved); no core prepared statement. A new one has to be reviewed and added here, because a core statement
# prepared for the asynchronous connection only aborts the world when the synchronous connection executes it.
DIRECT_COMMITS = {
    "forever/src/host/TbCharStore.h": 1,
    "forever/src/host/TbTravelNodeHelpers.h": 1,
    "forever/src/host/travel/TbTravelNodeCore.h": 1,
}

CORE_DIRECT_COMMIT = re.compile(r"\b(?:World|Character|Login|Hotfix)Database\s*\.\s*DirectCommitTransaction\s*\(")
CORE_DIRECT_EXECUTE = re.compile(r"\b(?:World|Character|Login|Hotfix)Database\s*\.\s*(?:DirectExecute|DirectPExecute)\s*\(")
CORE_STATEMENT_CALL = re.compile(r"\b(?:World|Character|Login|Hotfix)Database\s*\.\s*GetPreparedStatement\s*\(\s*(\w+)\s*\)")
CALL_NAME = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
FUNCTION_DEFINITION = re.compile(r"\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*(?:const\s*)?\{")

# A core helper that appends statements to a transaction, mapped to one statement it appends: enough to recognise a
# sync commit of an async-only statement even when the helper hides it.
CORE_HELPER_STATEMENTS = (
    (re.compile(r"\bItem::DeleteFromDB\b"), "CHAR_DEL_ITEM_INSTANCE"),
    (re.compile(r"\bItem::DeleteFromInventoryDB\b"), "CHAR_DEL_CHAR_INVENTORY_BY_ITEM"),
    (re.compile(r"\bSaveToDB\s*\("), "CHAR_DEL_ITEM_INSTANCE"),      # ITEM_REMOVED: SaveToDB deletes the item itself
    (re.compile(r"\bSendMailTo\s*\("), "CHAR_INS_MAIL"),
    (re.compile(r"\bSendAuctionSold\s*\("), "CHAR_INS_MAIL"),
    (re.compile(r"\bRemoveAuction\s*\("), "CHAR_DEL_AUCTION"),
)
NON_FUNCTIONS = {"if", "for", "while", "switch", "catch", "else", "do", "return", "sizeof", "alignof", "decltype",
                 "static_assert", "defined", "new", "delete", "throw", "operator"}


def core_text(relative):
    """The core file at the pin, from the FOREVER_CORE checkout or one beside the home directory (test_bg1_wiring.py's rule)."""
    candidates = []
    if os.environ.get("FOREVER_CORE"):
        candidates.append(Path(os.environ["FOREVER_CORE"]))
    candidates.append(Path.home() / "ForeverCore")
    candidates.append(Path.home() / f"ForeverCore-{PIN[:9]}")
    for core in candidates:
        if not (core / ".git").exists() and not (core / "src").exists():
            continue
        run = subprocess.run(["git", "-C", str(core), "show", f"{PIN}:src/server/{relative}"],
                             capture_output=True, text=True)
        if run.returncode == 0:
            return run.stdout
    return None


def core_statement_flags():
    """Every prepared statement's connection kinds at the pin, or None without a checkout."""
    flags = {}
    for relative in CORE_DATABASE_SOURCES:
        text = core_text(relative)
        if text is None:
            return None
        for statement, kind in PREPARE_STATEMENT.findall(text):
            flags.setdefault(statement, set()).add(kind)
    return flags


def async_only(flags):
    return {statement for statement, kinds in flags.items() if kinds == {"ASYNC"}}


def unparsed_core_prepares():
    """Files where a PrepareStatement call did not yield a name and a literal connection kind, so the sets are incomplete.

    The autogenerated hotfix file defines its two per-statement macros with `PrepareStatement(stmtBase##...`, which is
    not a statement of its own; those definition lines are skipped, every other call must parse.
    """
    unparsed = {}
    for relative in CORE_DATABASE_SOURCES:
        text = core_text(relative)
        if text is None:
            return None
        text = "\n".join(line for line in text.splitlines() if "##" not in line)
        calls = len(re.findall(r"PrepareStatement\(", text))
        parsed = len(PREPARE_STATEMENT.findall(text))
        if calls != parsed:
            unparsed[relative] = (calls, parsed)
    return unparsed


def blanked(text):
    """The same text with comment and string/char bodies blanked to spaces, so braces and calls can be matched safely."""
    chars = list(text)
    i = 0
    while i < len(text):
        if text.startswith("//", i):
            while i < len(text) and text[i] != "\n":
                chars[i] = " "
                i += 1
        elif text.startswith("/*", i):
            end = text.find("*/", i + 2)
            end = len(text) if end < 0 else end + 2
            for k in range(i, end):
                if chars[k] != "\n":
                    chars[k] = " "
            i = end
        elif text[i] in "\"'":
            quote = text[i]
            k = i + 1
            while k < len(text):
                if text[k] == "\\":
                    k += 2
                    continue
                if text[k] == quote:
                    k += 1
                    break
                k += 1
            for blank in range(i + 1, min(k - 1, len(text))):
                if chars[blank] != "\n":
                    chars[blank] = " "
            i = k
        else:
            i += 1
    return "".join(chars)


def enclosing_block(source, position):
    depth = 0
    i = position
    while i >= 0:
        if source[i] == "}":
            depth += 1
        elif source[i] == "{":
            if depth == 0:
                nested = 0
                for j in range(i, len(source)):
                    if source[j] == "{":
                        nested += 1
                    elif source[j] == "}":
                        nested -= 1
                        if nested == 0:
                            return source[i:j + 1]
                return source[i:]
            depth -= 1
        i -= 1
    return source


def local_function_bodies(source):
    bodies = {}
    for match in FUNCTION_DEFINITION.finditer(source):
        if match.group(1) in NON_FUNCTIONS:
            continue
        bodies.setdefault(match.group(1), []).append(enclosing_block(source, match.end() - 1))
    return bodies


def block_statements(block, functions, depth=0):
    """The core statements a transaction built in this block appends, following calls into this file's own functions."""
    names = set(CORE_STATEMENT_CALL.findall(block))
    for pattern, statement in CORE_HELPER_STATEMENTS:
        if pattern.search(block):
            names.add(statement)
    if depth < 2:
        for call in CALL_NAME.finditer(block):
            for body in functions.get(call.group(1), ()):
                names |= block_statements(body, functions, depth + 1)
    return names


def call_argument(source, open_paren):
    depth = 0
    for i in range(open_paren, len(source)):
        if source[i] == "(":
            depth += 1
        elif source[i] == ")":
            depth -= 1
            if depth == 0:
                return source[open_paren + 1:i]
    return source[open_paren + 1:]


def scan_source(name, text, async_names):
    """Every synchronous commit or execute in one source that reaches an async-only statement."""
    source = blanked(text)
    functions = local_function_bodies(source)
    findings = []
    for match in CORE_DIRECT_COMMIT.finditer(source):
        bad = sorted(block_statements(enclosing_block(source, match.start()), functions) & async_names)
        if bad:
            findings.append(f"{name}:{text.count(chr(10), 0, match.start()) + 1}: DirectCommitTransaction of async-only {', '.join(bad)}")
    for match in CORE_DIRECT_EXECUTE.finditer(source):
        argument = call_argument(source, source.index("(", match.start()))
        statement = CORE_STATEMENT_CALL.search(argument)
        if not statement:
            variable = argument.strip()
            if re.fullmatch(r"[A-Za-z_]\w*", variable):
                assigned = re.search(r"\b" + re.escape(variable) + r"\s*=\s*[^;]*?GetPreparedStatement\s*\(\s*(\w+)\s*\)",
                                     enclosing_block(source, match.start()))
                statement = assigned
        if statement and statement.group(1) in async_names:
            findings.append(f"{name}:{text.count(chr(10), 0, match.start()) + 1}: "
                            f"{(match.group(0)[:match.group(0).find('(')])} of async-only {statement.group(1)}")
    return findings


def direct_commit_counts():
    counts = {}
    for path in SCANNED:
        found = len(CORE_DIRECT_COMMIT.findall(blanked(path.read_text(encoding="utf-8", errors="replace"))))
        if found:
            counts[str(path.relative_to(ROOT))] = found
    return counts


class AsyncStatementsAreNeverDirectCommitted(unittest.TestCase):
    def test_the_prepare_list_is_read_from_the_pin(self):
        flags = core_statement_flags()
        if flags is None:
            self.skipTest(f"no core checkout at the pin {PIN[:9]} (set FOREVER_CORE)")
        self.assertEqual(flags["CHAR_DEL_ITEM_INSTANCE"], {"ASYNC"})
        self.assertEqual(flags["CHAR_DEL_CHAR_INVENTORY_BY_ITEM"], {"ASYNC"})
        self.assertEqual(flags["CHAR_INS_MAIL"], {"ASYNC"})
        # a statement the core prepares for the synchronous connection is not async-only
        self.assertNotEqual(flags["CHAR_UPD_AUCTION_EXPIRATION"], {"ASYNC"})
        self.assertGreater(len(async_only(flags)), 100)
        unparsed = unparsed_core_prepares()
        self.assertEqual(unparsed, {}, f"a PrepareStatement call was not parsed, so the async sets are incomplete: {unparsed}")

    def test_the_scanner_finds_a_direct_commit_of_an_async_statement(self):
        async_names = {"CHAR_DEL_ITEM_INSTANCE", "CHAR_INS_MAIL"}
        commit = ("void f(CharacterDatabaseTransaction& trans)\n{\n"
                  "    Item::DeleteFromDB(trans, 1);\n"
                  "    CharacterDatabase.DirectCommitTransaction(trans);\n}\n")
        self.assertTrue(scan_source("x.cpp", commit, async_names))
        raw = ("void f()\n{\n    auto trans = CharacterDatabase.BeginTransaction();\n"
               "    trans->Append(\"DELETE FROM t WHERE a = 1\");\n"
               "    CharacterDatabase.DirectCommitTransaction(trans);\n}\n")
        self.assertEqual(scan_source("x.cpp", raw, async_names), [])
        direct = ("void f() { CharacterDatabase.DirectExecute("
                  "CharacterDatabase.GetPreparedStatement(CHAR_INS_MAIL)); }\n")
        self.assertTrue(scan_source("x.cpp", direct, async_names))
        through_variable = ("void f()\n{\n"
                            "    auto stmt = CharacterDatabase.GetPreparedStatement(CHAR_DEL_ITEM_INSTANCE);\n"
                            "    CharacterDatabase.DirectExecute(stmt);\n}\n")
        self.assertTrue(scan_source("x.cpp", through_variable, async_names))
        through_helper = ("void QueueIt(CharacterDatabaseTransaction& trans)\n{\n"
                          "    MailDraft(\"s\", \"b\").SendMailTo(trans, MailReceiver(nullptr, 1), MailSender(), 0, 0);\n}\n"
                          "void f()\n{\n    auto trans = CharacterDatabase.BeginTransaction();\n"
                          "    QueueIt(trans);\n    CharacterDatabase.DirectCommitTransaction(trans);\n}\n")
        self.assertTrue(scan_source("x.cpp", through_helper, async_names))

    def test_nothing_directly_commits_an_async_statement(self):
        flags = core_statement_flags()
        if flags is None:
            self.skipTest(f"no core checkout at the pin {PIN[:9]} (set FOREVER_CORE)")
        async_names = async_only(flags)
        findings = []
        for path in SCANNED:
            findings.extend(scan_source(str(path.relative_to(ROOT)),
                                        path.read_text(encoding="utf-8", errors="replace"), async_names))
        self.assertEqual(findings, [], "\n".join(findings))

    def test_every_direct_commit_is_a_reviewed_raw_statement_site(self):
        counts = direct_commit_counts()
        self.assertEqual(sorted(counts), sorted(DIRECT_COMMITS),
                         f"a new DirectCommitTransaction: pass a core prepared statement through the async commit instead ({counts})")
        for name, expected in DIRECT_COMMITS.items():
            self.assertEqual(counts.get(name, 0), expected, f"{name}: the reviewed direct commits changed")


if __name__ == "__main__":
    unittest.main()
