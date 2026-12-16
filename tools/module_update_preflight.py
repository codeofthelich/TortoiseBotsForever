#!/usr/bin/env python3
"""Check whether a module update may restart a running world: allow or refuse, nothing else.

Run it after `cmake --install` and before restarting the worldserver. For every module SQL file (world, characters,
hotfixes) it works out whether the core's updater would run it at the next start, from the rows the updater recorded
in each database and the updater's own rules, then says whether a restart is safe:

  * world stopped: allowed. Nothing is stopped; the core's updater checks the SQL at the next start.
  * world running, the updater would run no module file: allowed, the restart may stop the world.
  * world running, the updater would run a module file, or the state cannot be read: refused. The message names the
    files or the database that could not be read. Stop the world for an offline update instead, or apply them first.

The files checked are <source-dir>/sql/tortoisebots/<database> under the worldserver's
SourceDirectory. A running world requires --source-dir to check the installed copy.
--worldserver-conf reads only Updates.Redundancy, Updates.AllowRehash and Updates.ArchivedRedundancy from
worldserver.conf and worldserver.conf.d/*.conf beside it; without it the core defaults (1, 1, 0) are assumed.

The tool only reads. It runs SELECT statements on a read-only session, writes nothing and never stops,
starts or restarts a service. Exit code 0 allows the restart, 1 refuses it, 2 is a usage error.

Usage:
    python3 tools/module_update_preflight.py --world running [--operation update|install]
        --source-dir DIR [--worldserver-conf FILE]
        [--db-host H] [--db-port N] [--db-user U] [--ask-pass | --db-pass P] [--db-defaults FILE]
        [--world-db NAME] [--characters-db NAME] [--hotfixes-db NAME]

Database settings also come from UPDATE_PREFLIGHT_DB_HOST, _PORT, _USER, _PASS and _DEFAULTS. Prefer a MySQL
option file (--db-defaults, with a [client] section) or --ask-pass to keep passwords off the command line.
"""
import argparse
import getpass
import hashlib
import os
import sys
import warnings
from pathlib import Path

DATABASES = ("world", "characters", "hotfixes")
OPERATIONS = ("install", "update")
UPDATER_DEFAULTS = {"Updates.Redundancy": True, "Updates.AllowRehash": True, "Updates.ArchivedRedundancy": False}
TRUE_WORDS = ("1", "y", "on", "yes", "true")
FALSE_WORDS = ("0", "n", "off", "no", "false")


def plan(operation, running, restart_required, migrations, config):
    """(allowed, would_stop_world) for one install or update.

    migrations is "clean", "pending" or "unknown"; any other value is treated like "unknown".
    """
    # Database.AutoUpdate.Enabled is deliberately not consulted: an absent, true or false key gives the
    # same answer, so no setting can turn pending or unreadable SQL into an allowed restart.
    del config
    if operation not in OPERATIONS:
        return (False, False)
    if not running or not restart_required:
        return (True, False)
    if migrations == "clean":
        return (True, True)
    return (False, False)


def file_hashes(data):
    """The two hashes the core's updater accepts for a file, as it writes them: CRLF folded to LF, then the raw bytes."""
    return (hashlib.sha1(data.replace(b"\r\n", b"\n")).hexdigest().upper(), hashlib.sha1(data).hexdigest().upper())


def local_files(folder):
    """(path, name, bytes) of every .sql file under folder, recursively, in the updater's file-name order."""
    folder = Path(folder)
    if not folder.is_dir():
        return []
    files = [(path.as_posix(), path.name, path.read_bytes()) for path in folder.rglob("*.sql") if path.is_file()]
    return sorted(files, key=lambda f: f[1])


def read_updater_settings(conf):
    """The three updater switches from worldserver.conf and worldserver.conf.d beside it; other keys are never kept."""
    settings = dict(UPDATER_DEFAULTS)
    conf = Path(conf)
    extra = conf.parent / "worldserver.conf.d"
    files = [conf] + (sorted(p for p in extra.rglob("*.conf") if p.is_file()) if extra.is_dir() else [])
    for path in files:
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            key, sep, value = line.partition("=")
            key = key.strip()
            if not sep or key not in settings:
                continue
            word = value.strip().replace('"', "").lower()
            # Like the core: an unreadable value gives the default, not the previous file's value.
            if word in TRUE_WORDS:
                settings[key] = True
            elif word in FALSE_WORDS:
                settings[key] = False
            else:
                settings[key] = UPDATER_DEFAULTS[key]
    return settings


def updater_would_run(files, applied, file_state, settings, present):
    """[(name, reason)] for each module file the core's updater would run at the next start.

    files: (SQL-root-relative path, name, bytes) in name order. applied: {name: (hash, state)} from `updates`. file_state: the
    include row's state, which the updater gives every file in that folder. present: every file name in every
    included folder the updater reads.
    """
    by_hash = {}
    for name, (stored, _) in applied.items():
        by_hash.setdefault(stored, []).append(name)
    run = []
    reapply_custom = False
    for path, name, data in files:
        custom = Path(path).parts[0] == "custom"
        baseline = custom and "_baseline_" in name
        row = applied.get(name)
        if row and not settings["Updates.Redundancy"]:
            continue
        if row and not settings["Updates.ArchivedRedundancy"] and row[1] == "ARCHIVED" and file_state == "ARCHIVED":
            continue
        normalized, raw = file_hashes(data)
        if row is None:
            # The updater keeps one of the names stored with this hash, which one is unspecified. It is a rename only
            # when that old file is gone; while it is still there the new name is applied as a new file.
            old = by_hash.get(normalized) or by_hash.get(raw) or []
            still_there = sorted(n for n in old if n in present)
            if still_there:
                run.append((name, "a copy of " + still_there[0] + ", which is still there, so it runs as a new file"))
            elif not old:
                run.append((name, "not applied yet"))
            continue
        stored = row[0]
        if settings["Updates.AllowRehash"] and stored == "":
            continue
        if stored not in (normalized, raw):
            if baseline:
                continue
            if stored == "":
                run.append((name, "recorded without a hash and Updates.AllowRehash is off, so it runs again"))
            else:
                run.append((name, "changed since it was applied"))
            reapply_custom = reapply_custom or custom
        elif reapply_custom and custom and not baseline:
            run.append((name, "runs again because an earlier custom file runs again"))
    return run


def resolve(path, source_dir):
    path = str(path or "")
    if path.startswith("$"):
        return Path(str(source_dir) + path[1:]) if source_dir else None
    return Path(path)


def is_module_row(path, database):
    return str(path or "").replace("\\", "/").rstrip("/").endswith("/sql/tortoisebots/" + database)


def read_status(cursor, database, settings, source_dir=None, files=None):
    """("clean" | "pending" | "unknown", detail) for one database, through a DB-API cursor.

    With source_dir the module files and the names in every included folder are read from disk the way the updater
    resolves `updates_include` ("$" = SourceDirectory). Without it, files are the checkout's copies and only they
    count as present. detail lists the files the updater would run, or says why the state could not be read.
    """
    cursor.execute("SELECT `path`, `state` FROM `updates_include`")
    include = cursor.fetchall()
    module = [(path, state) for path, state in include if is_module_row(path, database)]
    if not module:
        return ("unknown", ["no updates_include row for $/sql/tortoisebots/" + database
                            + ", so the core's updater does not deliver these files"])
    file_state = module[0][1]
    if source_dir is not None:
        folder = resolve(module[0][0], source_dir)
        if not folder.is_dir():
            return ("unknown", ["the folder of its updates_include row is missing under --source-dir"])
        sql_root = folder.parents[1]  # sql/tortoisebots/<database>
        files = [(Path(path).relative_to(sql_root), name, data) for path, name, data in local_files(folder)]
        present = set()
        for path, _ in include:
            where = resolve(path, source_dir)
            if where is not None and where.is_dir():
                present.update(name for _, name, _ in local_files(where))
    else:
        files = files or []
        present = {name for _, name, _ in files}
    names = [name for _, name, _ in files]
    duplicates = sorted({name for name in names if names.count(name) > 1})
    if duplicates:
        return ("unknown", ["duplicate SQL filename(s) " + ", ".join(duplicates) +
                            ": the updater tracks files by name, so only one of each would run"])
    cursor.execute("SELECT `name`, `hash`, `state` FROM `updates` ORDER BY `name` ASC")
    applied = {name: (stored or "", state) for name, stored, state in cursor.fetchall()}
    run = updater_would_run(files, applied, file_state, settings, present)
    return ("pending", [name + " (" + reason + ")" for name, reason in run]) if run else ("clean", [])


def describe_error(err):
    # Driver messages can carry the user and host; report the error class and number only.
    code = err.args[0] if err.args and isinstance(err.args[0], int) else None
    return type(err).__name__ + (" " + str(code) if code is not None else "")


def connect(args, database):
    import pymysql
    # pymysql lets an explicit argument override the option file, so pass only what was actually given.
    kw = {"database": database, "connect_timeout": 10}
    for key, value in (("host", args.db_host), ("port", args.db_port), ("user", args.db_user),
                       ("password", args.db_pass), ("read_default_file", args.db_defaults)):
        if value is not None:
            kw[key] = value
    return pymysql.connect(**kw)


def database_status(args, database, settings):
    try:
        conn = connect(args, getattr(args, database + "_db"))
    except ImportError:
        return ("unknown", ["the pymysql package is not installed (pip install pymysql)"])
    except Exception as err:  # noqa: BLE001 - every failure to connect reads as unknown
        return ("unknown", ["cannot connect (" + describe_error(err) + ")"])
    try:
        cursor = conn.cursor()
        cursor.execute("SET SESSION TRANSACTION READ ONLY")
        return read_status(cursor, database, settings, args.source_dir)
    except Exception as err:  # noqa: BLE001
        return ("unknown", ["cannot read the update tables (" + describe_error(err) + ")"])
    finally:
        conn.close()


def overall(statuses):
    states = {state for state, _ in statuses.values()}
    if "unknown" in states:
        return "unknown"
    return "pending" if "pending" in states else "clean"


def describe_settings(settings, from_conf):
    values = ", ".join(key + " " + ("1" if on else "0") for key, on in settings.items())
    return "Updater settings: " + values + (" (read from the worldserver config)" if from_conf
                                             else " (core defaults assumed; --worldserver-conf reads them)")


def report(operation, running, statuses, decision):
    allowed, _ = decision
    if not running:
        return ["ALLOW: the world is stopped, so nothing is stopped. The core's updater checks the SQL at the next start."]
    if allowed:
        return ["ALLOW: the core's updater would run no module SQL file in " + ", ".join(statuses)
                + ". The restart may stop the world."]
    lines = ["REFUSE: do not restart the running world for this " + operation + "."]
    for database, (state, detail) in statuses.items():
        if state == "pending":
            lines.append("  " + database + ": " + str(len(detail)) + " SQL file(s) the core's updater would run:")
            lines.extend("    " + name for name in detail)
        elif state == "unknown":
            lines.append("  " + database + ": SQL state unreadable: " + "; ".join(detail))
    lines.append("Stop the world for an offline update (the core's updater applies the files at the next start), "
                 "or apply them by hand, then run this check again.")
    return lines


def parse_args(argv):
    env = os.environ.get
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--world", required=True, choices=("running", "stopped"), help="state of the worldserver now")
    ap.add_argument("--operation", default="update", choices=OPERATIONS)
    ap.add_argument("--source-dir", default=None, help="worldserver SourceDirectory on this machine (required for a running world)")
    ap.add_argument("--worldserver-conf", default=None, help="worldserver.conf, read for the Updates.* switches only")
    ap.add_argument("--db-host", default=env("UPDATE_PREFLIGHT_DB_HOST"), help="default: the option file, else localhost")
    ap.add_argument("--db-port", type=int, default=int(env("UPDATE_PREFLIGHT_DB_PORT", "0")) or None)
    ap.add_argument("--db-user", default=env("UPDATE_PREFLIGHT_DB_USER"))
    password = ap.add_mutually_exclusive_group()
    password.add_argument("--ask-pass", action="store_true", help="prompt once for the database password without echo")
    password.add_argument("--db-pass", help="visible in process listings; prefer --db-defaults or --ask-pass")
    ap.add_argument("--db-defaults", default=env("UPDATE_PREFLIGHT_DB_DEFAULTS"), help="MySQL option file")
    for database in DATABASES:
        ap.add_argument("--" + database + "-db", default=database, help="name of the " + database + " database")
    args = ap.parse_args(argv)
    if args.world == "running" and not args.source_dir:
        ap.error("--source-dir is required for a running world to check the installed SQL")
    if args.db_pass is not None:
        print("Warning: --db-pass exposes the password in process listings. Use --db-defaults or --ask-pass.",
              file=sys.stderr)
    elif args.ask_pass and args.world == "running":
        try:
            with warnings.catch_warnings():
                warnings.simplefilter("error", getpass.GetPassWarning)
                args.db_pass = getpass.getpass("Database password: ")
        except (getpass.GetPassWarning, EOFError, OSError):
            ap.error("Cannot prompt securely. Use --db-defaults instead.")
    else:
        args.db_pass = env("UPDATE_PREFLIGHT_DB_PASS")
    return args


def main(argv=None):
    args = parse_args(argv)
    running = args.world == "running"
    statuses = {}
    notes = []
    if running:
        try:
            settings = read_updater_settings(args.worldserver_conf) if args.worldserver_conf else dict(UPDATER_DEFAULTS)
        except OSError as err:
            print("Cannot read --worldserver-conf (" + type(err).__name__ + ").", file=sys.stderr)
            return 2
        for database in DATABASES:
            statuses[database] = database_status(args, database, settings)
        notes.append(describe_settings(settings, args.worldserver_conf))
    decision = plan(operation=args.operation, running=running, restart_required=True,
                    migrations=overall(statuses) if running else "unknown", config={})
    print("\n".join(report(args.operation, running, statuses, decision) + notes))
    return 0 if decision[0] else 1


if __name__ == "__main__":
    sys.exit(main())
