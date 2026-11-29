#!/bin/sh
# msearch M2-G0.1 capability gate
#
# Notes on the query syntax in [8]:
#   FTS5's bare-word lexer accepts [a-zA-Z0-9_] only. Any term containing
#   '-', '.', or other punctuation must be wrapped in FTS5 double-quote
#   phrase syntax. So 'component-model' becomes '"component-model"'.
#   This is an FTS5 query-parser rule, not a tokenizer issue.
#
# Exit 0 on success.

set -e

DB="g0_capability.db"
rm -f "$DB"
trap 'rm -f "$DB"' EXIT

sqlite3 "$DB" <<'SQL'
.mode box
.headers off

.print "msearch M2-G0.1 capability gate"
.print "=============================="

.print ""
.print "[1] SQLite version"
SELECT sqlite_version();

.print ""
.print "[2] FTS5 compile options"
SELECT compile_options FROM pragma_compile_options
  WHERE compile_options LIKE '%FTS5%';

.print ""
.print "[3] FTS5 basic (create + insert + match)"
CREATE VIRTUAL TABLE b USING fts5(body);
INSERT INTO b(body) VALUES('WASI component model');
SELECT '  match rowid: ' || rowid FROM b WHERE b MATCH 'wasi';

.print ""
.print "[4] FTS5 contentless (content='')"
CREATE VIRTUAL TABLE cl USING fts5(body, content='');
INSERT INTO cl(rowid,body) VALUES(1,'WASI component model');
SELECT '  match rowid: ' || rowid FROM cl WHERE cl MATCH 'wasi';

.print ""
.print "[5] FTS5 contentless-delete"
CREATE VIRTUAL TABLE cld USING fts5(body, content='', contentless_delete=1);
INSERT INTO cld(rowid,body) VALUES(1,'WASI component model');
SELECT '  before delete: ' || rowid FROM cld WHERE cld MATCH 'wasi';
DELETE FROM cld WHERE rowid=1;
SELECT '  after delete:  ' || COALESCE(CAST(rowid AS TEXT),'(none)')
  FROM cld WHERE cld MATCH 'wasi';

.print ""
.print "[6] FTS5 integrity-check"
INSERT INTO cld(cld) VALUES('integrity-check');
SELECT '  integrity-check: OK';

.print ""
.print "[7] Tokenizer behavior (unicode61 tokenchars '_-')"
CREATE VIRTUAL TABLE tok USING fts5(body, content='',
  tokenize = 'unicode61 tokenchars ''_-''');
INSERT INTO tok(rowid,body) VALUES
  (1,'component-model'),
  (2,'component_model'),
  (3,'wasi.preview1'),
  (4,'wasm32-wasi'),
  (5,'wasm32-unknown-wasi'),
  (6,'http://example.com/'),
  (7,'This is ordinary prose. Next sentence.');
CREATE VIRTUAL TABLE tok_vocab USING fts5vocab(tok, 'row');
.print 'Indexed terms:'
SELECT '    ' || term || '  (doc ' || doc || ')'
  FROM tok_vocab ORDER BY term;

.print ""
.print "[8] Query behavior with corrected config"
.print '    (terms with punctuation use FTS5 double-quote phrase syntax)'
SELECT '  "component-model"  : ' || COUNT(*) FROM tok WHERE tok MATCH '"component-model"';
SELECT '  component_model    : ' || COUNT(*) FROM tok WHERE tok MATCH 'component_model';
SELECT '  component          : ' || COUNT(*) FROM tok WHERE tok MATCH 'component';
SELECT '  model              : ' || COUNT(*) FROM tok WHERE tok MATCH 'model';
SELECT '  wasi               : ' || COUNT(*) FROM tok WHERE tok MATCH 'wasi';
SELECT '  preview1           : ' || COUNT(*) FROM tok WHERE tok MATCH 'preview1';
SELECT '  example            : ' || COUNT(*) FROM tok WHERE tok MATCH 'example';
SELECT '  prose              : ' || COUNT(*) FROM tok WHERE tok MATCH 'prose';
SELECT '  sentence           : ' || COUNT(*) FROM tok WHERE tok MATCH 'sentence';
SELECT '  http               : ' || COUNT(*) FROM tok WHERE tok MATCH 'http';
SELECT '  ordinary           : ' || COUNT(*) FROM tok WHERE tok MATCH 'ordinary';
SELECT '  prose AND next     : ' || COUNT(*) FROM tok WHERE tok MATCH 'prose AND next';
SQL

echo ""
echo "G0.1 complete"
echo ""
echo "Expected results"
echo "----------------"
echo "  [5]  before=1, after=(none)   contentless_delete works"
echo "  [6]  integrity-check OK"
echo "  [7]  prose and sentence appear without trailing dots"
echo "       wasi and preview1 appear as separate terms"
echo "  [8]  \"component-model\" : 1   (quoted phrase)"
echo "       component_model   : 1"
echo "       wasi              : 1"
echo "       preview1           : 1"
echo "       prose              : 1"
echo "       sentence           : 1"
echo "       example            : 1"
echo "       http               : 1"
echo "       ordinary           : 1"
echo "       component          : 0   expected — dash is a tokenchar"
echo "       model              : 0   expected"
echo "       prose AND next     : 1"