CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -D_DEFAULT_SOURCE -Iinclude -Ithird_party/jsmn
LDLIBS  ?= -lsqlite3 -lcurl -lm

# libpsl (eTLD+1) and zlib (sitemap gzip) are optional; detect at build time.
HAVE_LIBPSL := $(shell pkg-config --exists libpsl 2>/dev/null && echo 1)
HAVE_ZLIB   := $(shell pkg-config --exists zlib 2>/dev/null && echo 1)
ifdef HAVE_LIBPSL
CFLAGS += -DHAVE_LIBPSL $(shell pkg-config --cflags libpsl)
LDLIBS += $(shell pkg-config --libs libpsl)
endif
ifdef HAVE_ZLIB
CFLAGS += -DHAVE_ZLIB
LDLIBS += -lz
endif

# Windows (MinGW/MSYS) needs Winsock; POSIX needs pthreads.
ifeq ($(OS),Windows_NT)
LDLIBS += -lws2_32
else
LDLIBS += -pthread
endif

SRC := src/main.c src/agent.c src/agent_cap.c src/protocol.c src/query.c src/rank.c \
       src/db.c src/search.c src/search_brave.c src/search_searxng.c \
       src/search_host.c src/search_native.c src/search_ddg.c src/url.c src/cli.c \
       src/ms_log.c src/fetch/ssrf.c src/fetch/transport.c src/fetch/robots.c \
       src/extract/classify.c src/extract/extract.c src/extract/links.c \
       src/evidence/claims.c src/evidence/gate.c \
       src/relation/fingerprints.c src/model/provider.c src/server/http.c \
       src/json.c \
       src/export/formats.c src/query/overview.c src/render/chart.c src/tui/app.c \
       src/core/update.c src/core/net.c src/core/ollama.c \
       src/core/semantics.c src/core/crawl.c src/core/report.c \
       src/core/worker.c src/core/cache.c src/core/errors.c src/core/autofix.c \
       src/core/guide.c src/core/discover.c src/core/relevance.c src/core/intensity.c \
       src/core/collections.c src/core/tips.c src/core/auto.c \
       src/core/ingest.c src/core/ds.c src/core/dedup.c \
       third_party/jsmn/jsmn.c
OBJ := $(SRC:.c=.o)

all: msearch

msearch: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDLIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

TESTOBJ := $(filter-out src/main.o,$(OBJ))

tests/test_m0:            tests/test_m0.c            $(TESTOBJ)
tests/test_provider:      tests/test_provider.c      $(TESTOBJ)
tests/test_url:           tests/test_url.c           $(TESTOBJ)
tests/test_db:            tests/test_db.c            $(TESTOBJ)
tests/test_agent:         tests/test_agent.c         $(TESTOBJ)
tests/test_native_filter: tests/test_native_filter.c $(TESTOBJ)
tests/test_extract:       tests/test_extract.c       $(TESTOBJ)
tests/test_m34:           tests/test_m34.c           $(TESTOBJ)
tests/test_chart:         tests/test_chart.c         src/render/chart.o
tests/test_migrate:       tests/test_migrate.c       $(TESTOBJ)
tests/test_frontier:      tests/test_frontier.c      $(TESTOBJ)
tests/test_guide:         tests/test_guide.c         $(TESTOBJ)
tests/test_registry:      tests/test_registry.c      $(TESTOBJ)
tests/test_relevance:     tests/test_relevance.c     $(TESTOBJ)
tests/test_intensity:     tests/test_intensity.c     $(TESTOBJ)
tests/test_render_source: tests/test_render_source.c $(TESTOBJ)
tests/test_collections:   tests/test_collections.c   $(TESTOBJ)
tests/test_tips:          tests/test_tips.c          $(TESTOBJ)
tests/test_profile:       tests/test_profile.c       $(TESTOBJ)
tests/test_native_attach: tests/test_native_attach.c $(TESTOBJ)
tests/test_seeds:        tests/test_seeds.c        $(TESTOBJ)
tests/test_ds:           tests/test_ds.c           $(TESTOBJ)
tests/test_ingest:       tests/test_ingest.c       $(TESTOBJ)
tests/test_dedup:        tests/test_dedup.c        $(TESTOBJ)
tests/test_evidence:     tests/test_evidence.c     $(TESTOBJ)
tests/test_evidence_lab: tests/test_evidence_lab.c tests/fixtures/evidence/labelled_cases.c $(TESTOBJ)
tests/test_platform:     tests/test_platform.c     $(TESTOBJ)
tests/test_agent_cap:    tests/test_agent_cap.c    $(TESTOBJ)
tests/test_redirect:     tests/test_redirect.c     $(TESTOBJ)
tests/test_http:         tests/test_http.c         $(TESTOBJ)
tests/test_robots:       tests/test_robots.c       $(TESTOBJ)
tests/test_domain:       tests/test_domain.c       $(TESTOBJ)
tests/test_native_coll:  tests/test_native_coll.c  $(TESTOBJ)

tests/test_m0 tests/test_provider tests/test_url tests/test_db \
      tests/test_agent tests/test_native_filter tests/test_extract tests/test_m34 \
      tests/test_chart tests/test_migrate tests/test_frontier tests/test_guide \
      tests/test_registry tests/test_relevance tests/test_intensity \
      tests/test_render_source tests/test_collections tests/test_tips tests/test_profile \
      tests/test_native_attach tests/test_seeds tests/test_ds tests/test_ingest tests/test_dedup \
      tests/test_evidence tests/test_agent_cap tests/test_redirect tests/test_http tests/test_robots tests/test_domain tests/test_native_coll:
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

test: tests/test_m0 tests/test_provider tests/test_url tests/test_db \
      tests/test_agent tests/test_native_filter tests/test_extract tests/test_m34 \
      tests/test_chart tests/test_migrate tests/test_frontier tests/test_guide \
      tests/test_registry tests/test_relevance tests/test_intensity \
      tests/test_render_source tests/test_collections tests/test_tips tests/test_profile \
      tests/test_native_attach tests/test_seeds tests/test_ds tests/test_ingest tests/test_dedup \
      tests/test_evidence tests/test_evidence_lab tests/test_agent_cap tests/test_redirect tests/test_http tests/test_robots tests/test_domain tests/test_native_coll tests/test_platform
	@for t in tests/test_m0 tests/test_provider tests/test_url tests/test_db \
	          tests/test_agent tests/test_native_filter tests/test_extract \
	          tests/test_m34 tests/test_chart tests/test_migrate \
	          tests/test_frontier tests/test_guide tests/test_registry \
	          tests/test_relevance tests/test_intensity \
	          tests/test_render_source tests/test_collections tests/test_tips tests/test_profile \
	          tests/test_native_attach tests/test_seeds tests/test_ds tests/test_ingest tests/test_dedup \
	          tests/test_evidence tests/test_evidence_lab tests/test_agent_cap tests/test_redirect tests/test_http tests/test_robots tests/test_domain tests/test_native_coll tests/test_platform; do \
	  echo "== $$t"; ./$$t || exit 1; done

test-live: msearch
	@if [ -z "$$MSEARCH_BRAVE_API_KEY" ]; then \
	  echo "test-live: MSEARCH_BRAVE_API_KEY not set"; exit 2; fi
	MSEARCH_PROVIDER=brave ./msearch "What is the WASI component model?"

clean:
	rm -f $(OBJ) msearch \
	      tests/g0_scale \
      tests/test_m0 tests/test_provider tests/test_url \
      tests/test_db tests/test_agent tests/test_native_filter tests/test_extract tests/test_m34 \
	      tests/test_migrate \
	      tests/test_frontier tests/test_guide tests/test_registry \
	      tests/test_relevance tests/test_intensity \
	      tests/test_render_source tests/test_collections tests/test_tips tests/test_profile \
	      tests/test_native_attach tests/test_seeds tests/test_ds tests/test_ingest tests/test_dedup \
	      tests/test_evidence tests/test_evidence_lab tests/test_platform \
	      tests/test_agent_cap \
	      tests/test_redirect tests/test_http tests/test_robots tests/test_domain tests/test_native_coll \
	      g0_capability.db tests/g0_capability.db \
	      g0_scale_*.db g0_scale_*.db-journal

# --- M2-G0 measurement tools ---

tests/g0_scale: tests/g0_scale.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

g0-capability:
	@sh tests/g0_capability.sh

g0-scale: tests/g0_scale
	./tests/g0_scale

g0: g0-capability g0-scale

.PHONY: all clean test test-live g0 g0-capability g0-scale