# SPDX-License-Identifier: MIT
CXX ?= c++
PKG_CONFIG ?= pkg-config
PYTHON ?= python3
QMAKE6 ?= qmake6
PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
BUILD_DIR ?= build
VERSION := 0.1.0-alpha.6
SOURCE_DATE_EPOCH ?= 1
KNOWLEDGE_BINARY ?= synapse-knowledge
EDITOR_BINARY ?= synapse-editor
DOC_BINARY ?= synapse-doc
CHART_BINARY ?= synapse-chart

BASE_CPPFLAGS = -D_FORTIFY_SOURCE=3 -DSYNAPSE_KNOWLEDGE_GUI_VERSION='"$(VERSION)"'
BASE_CXXFLAGS = -O2 -g -std=c++17 -Wall -Wextra -Wpedantic -Werror \
	-fstack-protector-strong -fPIC -march=x86-64 -mtune=generic
BASE_LDFLAGS = -Wl,-z,relro,-z,now -pie
PKGS = Qt6Core Qt6Gui Qt6Widgets
TEST_PKGS = Qt6Core Qt6Gui Qt6Widgets Qt6Test
CXX_COMPAT := $(if $(findstring clang,$(shell $(CXX) --version 2>/dev/null)),-Wno-c++26-extensions,) \
	$(if $(findstring GCC,$(shell $(CXX) --version 2>/dev/null)),-Wno-sfinae-incomplete,)
QT6_LIBEXECS := $(shell $(QMAKE6) -query QT_HOST_LIBEXECS 2>/dev/null)
MOC6 ?= $(QT6_LIBEXECS)/moc
RCC6 ?= $(QT6_LIBEXECS)/rcc
LRELEASE6 ?= lrelease6

CPPFLAGS ?=
CXXFLAGS ?=
LDFLAGS ?=
LDLIBS ?=
REPRO_FLAGS = -ffile-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fdebug-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fmacro-prefix-map=$(abspath $(BUILD_DIR))=build \
	-ffile-prefix-map=$(CURDIR)=. -fdebug-prefix-map=$(CURDIR)=. \
	-fmacro-prefix-map=$(CURDIR)=.

TARGET = $(BUILD_DIR)/synapse-knowledge-gui
SOURCES = gui/main.cpp gui/models.cpp gui/json_command.cpp \
	gui/source_projection.cpp gui/doc_preview.cpp gui/session.cpp \
	gui/localization.cpp gui/window.cpp
HEADERS = gui/models.h gui/json_command.h gui/source_projection.h \
	gui/doc_preview.h gui/session.h gui/localization.h gui/window.h
MOC = $(BUILD_DIR)/moc_models.cpp $(BUILD_DIR)/moc_session.cpp \
	$(BUILD_DIR)/moc_localization.cpp
LOCALES := $(shell tr '\n' ' ' < gui/i18n/locales.txt)
FALLBACK_LOCALES := $(filter-out en_US,$(LOCALES))
QM := $(addprefix $(BUILD_DIR)/i18n/synapse-knowledge_,$(addsuffix .qm,$(LOCALES)))
QRC_FILE = $(BUILD_DIR)/resources.qrc
RCC = $(BUILD_DIR)/qrc_resources.cpp
TEST_MOC = $(BUILD_DIR)/test_gui_session.moc
TEST_TARGET = $(BUILD_DIR)/test-gui-session

.PHONY: all clean test install check-dependencies check-test-dependencies
all: check-dependencies $(TARGET)

check-dependencies:
	@$(PKG_CONFIG) --exists $(PKGS) \
		&& test -x "$(MOC6)" && test -x "$(RCC6)" \
		&& command -v "$(LRELEASE6)" >/dev/null \
		&& command -v "$(PYTHON)" >/dev/null \
		|| { echo 'synapse-knowledge-gui: Qt 6 development tools are unavailable' >&2; exit 1; }

check-test-dependencies: check-dependencies
	@$(PKG_CONFIG) --exists $(TEST_PKGS) \
		|| { echo 'synapse-knowledge-gui: Qt 6 Test SDK is unavailable' >&2; exit 1; }

$(BUILD_DIR):
	install -d -m 0755 "$@"

$(BUILD_DIR)/moc_%.cpp: gui/%.h | $(BUILD_DIR)
	"$(MOC6)" -f "$*.h" -o "$@" "$<"

$(BUILD_DIR)/i18n/synapse-knowledge_en_US.qm: gui/i18n/synapse-knowledge_en_US.ts | $(BUILD_DIR)
	install -d -m 0755 "$(BUILD_DIR)/i18n"
	"$(LRELEASE6)" -silent -fail-on-unfinished -fail-on-invalid "$<" -qm "$@"

$(BUILD_DIR)/i18n/synapse-knowledge_%.qm: gui/i18n/locales.txt \
		gui/i18n/synapse-knowledge_en_US.ts tools/generate-fallback-catalog.py | $(BUILD_DIR)
	install -d -m 0755 "$(BUILD_DIR)/i18n/ts"
	$(PYTHON) tools/generate-fallback-catalog.py --locale "$*" \
		--base gui/i18n/synapse-knowledge_en_US.ts \
		--output "$(BUILD_DIR)/i18n/ts/synapse-knowledge_$*.ts"
	"$(LRELEASE6)" -silent -fail-on-invalid \
		"$(BUILD_DIR)/i18n/ts/synapse-knowledge_$*.ts" -qm "$@"

$(QRC_FILE): gui/i18n/locales.txt $(QM) | $(BUILD_DIR)
	{ printf '%s\n' '<!DOCTYPE RCC><RCC version="1.0"><qresource prefix="/i18n">'; \
	  printf '%s\n' '<file alias="locales.txt">$(abspath gui/i18n/locales.txt)</file>'; \
	  for locale in $(LOCALES); do \
	    printf '%s\n' "<file alias=\"synapse-knowledge_$$locale.qm\">$(abspath $(BUILD_DIR))/i18n/synapse-knowledge_$$locale.qm</file>"; \
	  done; \
	  printf '%s\n' '</qresource></RCC>'; } >"$@"

$(RCC): $(QRC_FILE) | $(BUILD_DIR)
	SOURCE_DATE_EPOCH="$(SOURCE_DATE_EPOCH)" "$(RCC6)" -o "$@" "$<"

$(TARGET): $(SOURCES) $(HEADERS) $(MOC) $(RCC) | $(BUILD_DIR)
	$(CXX) $(BASE_CPPFLAGS) $(CPPFLAGS) $(BASE_CXXFLAGS) $(CXXFLAGS) \
		$(REPRO_FLAGS) $(CXX_COMPAT) -Igui \
		$(shell $(PKG_CONFIG) --cflags $(PKGS)) -o "$@" \
		$(SOURCES) $(MOC) $(RCC) $(BASE_LDFLAGS) $(LDFLAGS) \
		$(shell $(PKG_CONFIG) --libs $(PKGS)) $(LDLIBS)

$(TEST_MOC): tests/test_gui_session.cpp | $(BUILD_DIR)
	"$(MOC6)" -o "$@" "$<"

$(TEST_TARGET): tests/test_gui_session.cpp $(filter-out gui/main.cpp,$(SOURCES)) \
		$(HEADERS) $(MOC) $(RCC) $(TEST_MOC) | $(BUILD_DIR)
	$(CXX) $(BASE_CPPFLAGS) $(CPPFLAGS) $(BASE_CXXFLAGS) $(CXXFLAGS) \
		$(REPRO_FLAGS) $(CXX_COMPAT) -Igui -I$(BUILD_DIR) \
		$(shell $(PKG_CONFIG) --cflags $(TEST_PKGS)) -o "$@" \
		tests/test_gui_session.cpp $(filter-out gui/main.cpp,$(SOURCES)) \
		$(MOC) $(RCC) $(BASE_LDFLAGS) $(LDFLAGS) \
		$(shell $(PKG_CONFIG) --libs $(TEST_PKGS)) $(LDLIBS)

test: check-test-dependencies $(TARGET) $(TEST_TARGET)
	$(PYTHON) tools/check-i18n.py
	QT_QPA_PLATFORM=offscreen \
		SYNAPSE_KNOWLEDGE_TEST_BACKEND="$(KNOWLEDGE_BINARY)" \
		SYNAPSE_KNOWLEDGE_TEST_EDITOR="$(EDITOR_BINARY)" \
		SYNAPSE_KNOWLEDGE_TEST_DOC="$(DOC_BINARY)" \
		SYNAPSE_KNOWLEDGE_TEST_CHART="$(CHART_BINARY)" \
		"$(abspath $(TEST_TARGET))"
	./tests/run_gui.sh "$(abspath $(TARGET))" "$(KNOWLEDGE_BINARY)" \
		"$(EDITOR_BINARY)" "$(DOC_BINARY)" "$(CHART_BINARY)"

install: all
	install -D -m 0755 "$(TARGET)" "$(DESTDIR)$(BINDIR)/synapse-knowledge-gui"
	install -D -m 0644 data/org.synapse.Knowledge.desktop \
		"$(DESTDIR)$(DATADIR)/applications/org.synapse.Knowledge.desktop"
	install -D -m 0644 gui/plugin.json \
		"$(DESTDIR)$(DATADIR)/synapse/plugins/synapse-knowledge-gui/plugin.json"
	for catalog in $(QM); do \
		install -D -m 0644 "$$catalog" \
			"$(DESTDIR)$(DATADIR)/synapse-knowledge-gui/i18n/$${catalog##*/}"; \
	done
	install -D -m 0644 README.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge-gui/README.md"
	install -D -m 0644 CHANGELOG.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge-gui/CHANGELOG.md"
	install -D -m 0644 docs/architecture.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge-gui/architecture.md"
	install -D -m 0644 docs/json-contracts.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge-gui/json-contracts.md"
	install -D -m 0644 docs/localization.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge-gui/localization.md"
	install -D -m 0644 LICENSE \
		"$(DESTDIR)$(DATADIR)/licenses/synapse-knowledge-gui/LICENSE"

clean:
	rm -rf "$(BUILD_DIR)"
