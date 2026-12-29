// SPDX-License-Identifier: MIT
workspace "Synapse Knowledge GUI" "Unprivileged C++17 Qt 6 Widgets desktop presentation client for Synapse Knowledge tools (0.1.0-alpha.6)." {

    !identifiers hierarchical

    model {
        author = person "Knowledge Author" "Desktop user browsing, searching, editing, and organizing a local Markdown vault."

        synapseKnowledge = softwareSystem "synapse-knowledge" "Authoritative C17 CLI for vault inventory, contentless FTS5 search, backlinks, and depth-bounded local graph projection." "External Authority"
        synapseDoc = softwareSystem "synapse-doc" "Authoritative CLI for Markdown semantic presentation and target-range link-rewrite planning." "External Authority"
        synapseEditor = softwareSystem "synapse-editor" "Authoritative CLI for lossless document inspection, edit plans, atomic writes, exclusive create/rename, CAS backlink rewrites, attachment import, and watch." "External Authority"
        synapseChart = softwareSystem "synapse-chart" "Authoritative CLI/viewer for validated knowledge-graph layout and interactive rendering." "External Authority"
        localVault = softwareSystem "Local Markdown Vault & Cache" "User-owned Markdown directory and disposable SYNAPSE_KNOWLEDGE_CACHE_HOME index; never mutated directly by Qt." "External Storage"

        gui = softwareSystem "Synapse Knowledge GUI" "Unprivileged C++17 Qt 6 Widgets desktop client orchestrating four external CLI authorities via bounded direct-argv QProcess and exact-major JSON contracts." {
            app = container "synapse-knowledge-gui" "Single desktop process (Qt 6 Core, Gui, Widgets) with embedded QRC 64-locale catalogs." "C++17 / Qt 6 Widgets" {
                mainHost = component "Host Bootstrap (main.cpp)" "Parses CLI options, resolves sibling or /usr/bin provider paths, enforces deterministic C.UTF-8 CLI help/version, wires test lifecycle." "C++17 / Qt 6"
                window = component "KnowledgeWindow (window.cpp)" "Main window, toolbar actions, NoteFilterProxy, sidebar list/search views, Source & Rendered Preview tabs, backlinks pane, dialogs, RTL layout." "Qt 6 Widgets"
                session = component "KnowledgeSession (session.cpp)" "Central state machine, strict exact-key/exact-major JSON validator, transaction coordinator, and private 0700 QTemporaryDir manager." "C++17 / Qt 6 Core"
                models = component "Presentation Models (models.cpp)" "Read-only NoteModel, SearchResultModel, and BacklinkModel (QAbstractListModel) serving validated data to Qt views." "Qt 6 Core"
                projection = component "Source Projection (source_projection.cpp)" "Exact UTF-16 <-> UTF-8 byte-range mapping, BOM/CRLF preservation, and single-range diff builder for Editor plans." "C++17 / Qt 6 Core"
                docPreview = component "Document Preview Renderer (doc_preview.cpp)" "Renders validated synapse.doc.presentation/v1 blocks and runs into native QTextDocument without HTML or remote media." "Qt 6 Gui"
                localization = component "LocalizationManager (localization.cpp)" "Loads pinned 64-locale manifest and embedded .qm catalogs from QRC with complete en_US fallback and RTL detection." "Qt 6 Core / QRC"
                jsonCommand = component "Bounded Process Runner (json_command.cpp)" "Executes providers via direct-argv QProcess under C.UTF-8 with setsid(), bounded stdout/stderr, timeouts, and whole-group SIGKILL." "C++17 / POSIX / Qt 6"
            }
        }

        author -> gui "Navigates, searches, edits, renames, imports attachments, and opens graphs" "Qt 6 Widgets UI"
        author -> gui.app.window "Interacts via keyboard shortcuts, toolbar, and panes" "Wayland / X11"

        gui -> synapseKnowledge "Queries notes, FTS search, backlinks, local graph, and index refresh" "Direct-argv QProcess / JSON v1"
        gui -> synapseDoc "Requests semantic presentation and link-rewrite byte ranges" "Direct-argv QProcess / JSON v1"
        gui -> synapseEditor "Inspects, previews/writes edit plans, watches, creates, renames, rewrites backlinks, imports attachments" "Direct-argv QProcess / JSON v1"
        gui -> synapseChart "Launches interactive depth-2 local graph view from private packet" "Direct-argv QProcess / JSON v1"

        synapseKnowledge -> localVault "Reads Markdown files and updates disposable cache index" "POSIX filesystem / SQLite FTS5"
        synapseDoc -> localVault "Reads Markdown files or GUI private snapshots" "Read-only POSIX filesystem"
        synapseEditor -> localVault "Reads and atomically publishes Markdown notes and attachments" "Atomic POSIX filesystem / CAS"
        synapseChart -> localVault "Reads GUI private graph packet only" "Read-only POSIX filesystem"

        gui.app.mainHost -> gui.app.localization "Initializes pinned locale and en_US fallback"
        gui.app.mainHost -> gui.app.session "Injects canonical provider executables and opens vault"
        gui.app.mainHost -> gui.app.window "Constructs and displays main window"
        gui.app.window -> gui.app.session "Dispatches debounced edits (90 ms), search (300 ms), and explicit mutation commands"
        gui.app.window -> gui.app.models "Binds QListView widgets to NoteModel, SearchResultModel, BacklinkModel"
        gui.app.window -> gui.app.docPreview "Renders validated DocumentPreview into QTextBrowser"
        gui.app.window -> gui.app.localization "Switches runtime locale and updates RTL layout direction"
        gui.app.session -> gui.app.models "Replaces validated model records after strict contract parsing"
        gui.app.session -> gui.app.projection "Projects raw UTF-8 to Qt UTF-16 and builds exact byte-range replacements"
        gui.app.session -> gui.app.jsonCommand "Executes bounded provider commands with per-operation timeouts and output caps"
        gui.app.jsonCommand -> synapseKnowledge "Spawns notes, search, backlinks, graph, index" "Direct argv / C.UTF-8 / setsid()"
        gui.app.jsonCommand -> synapseDoc "Spawns present, rewrite-links" "Direct argv / C.UTF-8 / setsid()"
        gui.app.jsonCommand -> synapseEditor "Spawns inspect, apply, watch, create, rename, rewrite-backlinks, import-attachment" "Direct argv / C.UTF-8 / setsid()"
        gui.app.jsonCommand -> synapseChart "Spawns view" "Direct argv / C.UTF-8 / setsid()"

        deploymentEnvironment "Linux Desktop Workstation" {
            deploymentNode "Unprivileged User Session" "Linux x86-64 (Wayland / X11 or QT_QPA_PLATFORM=offscreen)" {
                deploymentNode "GUI Host Process" "/usr/bin/synapse-knowledge-gui (C++17, PIE, RELRO, FORTIFY=3)" {
                    containerInstance gui.app
                }
                deploymentNode "Private Staging Directories" "QTemporaryDir (mode 0700, files mode 0600, cleaned after use)" {
                    infrastructureNode "planDirectory_" "Temporary create payloads, edit plans, and bounded attachment snapshots (<= 64 MiB)" "Private tmpfs / TMPDIR"
                    infrastructureNode "derivedDirectory_" "Temporary Doc preview snapshots, Doc rewrite plans, backlink transaction plans, Chart graph packets" "Private tmpfs / TMPDIR"
                }
                deploymentNode "Isolated Child Process Sessions" "Direct-argv QProcess with setsid(), LC_ALL=C.UTF-8, whole-group SIGKILL" {
                    softwareSystemInstance synapseKnowledge
                    softwareSystemInstance synapseDoc
                    softwareSystemInstance synapseEditor
                    softwareSystemInstance synapseChart
                }
                deploymentNode "Local Filesystem" "User-owned directories" {
                    softwareSystemInstance localVault
                }
            }
        }
    }

    views {
        systemContext gui "01-system-context" "System Context: Synapse Knowledge GUI and its four external CLI authorities." {
            include *
            autoLayout lr
        }

        component gui.app "02-containers-components" "Component View: Internal building blocks of synapse-knowledge-gui." {
            include *
            autoLayout tb
        }

        dynamic gui.app "03-runtime-backlink-rewrite" "Runtime View: Two-phase Rename and Rewrite Backlinks workflow." {
            author -> gui.app.window "Triggers Rename and rewrite backlinks"
            gui.app.window -> gui.app.session "renameNoteAndBacklinks(destinationId)"
            gui.app.session -> gui.app.jsonCommand "Inspects each saved backlink source via synapse-editor"
            gui.app.session -> gui.app.jsonCommand "Validates link ranges via synapse-doc rewrite-links"
            gui.app.session -> gui.app.jsonCommand "TX 1: synapse-editor rename --base-sha256 --write"
            gui.app.session -> gui.app.jsonCommand "TX 2a: synapse-editor rewrite-backlinks dry-run preview"
            gui.app.session -> gui.app.jsonCommand "TX 2b: single non-retrying --write CAS transaction"
            gui.app.session -> gui.app.jsonCommand "Refreshes index via synapse-knowledge index"
            autoLayout lr
        }

        deployment gui "Linux Desktop Workstation" "04-deployment" "Deployment View: Unprivileged desktop process, private staging, and isolated provider sessions." {
            include *
            autoLayout tb
        }

        theme default
    }
}
