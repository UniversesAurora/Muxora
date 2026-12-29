#!/usr/bin/env node
// Converts selected command completion specs from withfig/autocomplete (.ts)
// into compact runtime JSON files under src/completion/specs/.
//
// Usage: node tools/convert-command-specs.mjs [--source <fig-autocomplete-dir>] [--output <dir>]

import fs from "node:fs";
import { registerHooks } from "node:module";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const REPOSITORY = path.resolve(import.meta.dirname, "..");

// Common terminal and server commands to bundle.
const COMMANDS = [
    "apt",
    "cargo",
    "cat",
    "cd",
    "chmod",
    "chown",
    "cmake",
    "cp",
    "crontab",
    "curl",
    "cut",
    "df",
    "diff",
    "dig",
    "docker",
    "docker-compose",
    "dpkg",
    "du",
    "env",
    "fd",
    "file",
    "find",
    "gh",
    "git",
    "go",
    "grep",
    "head",
    "htop",
    "jq",
    "kill",
    "kubectl",
    "less",
    "ln",
    "ls",
    "lsblk",
    "lsof",
    "make",
    "mkdir",
    "mount",
    "mv",
    "node",
    "npm",
    "nvim",
    "ping",
    "pkill",
    "pnpm",
    "ps",
    "python3",
    "rg",
    "rm",
    "rsync",
    "scp",
    "sed",
    "sftp",
    "sort",
    "ssh",
    "ssh-keygen",
    "stat",
    "sudo",
    "sysctl",
    "systemctl",
    "tail",
    "tar",
    "tee",
    "tmux",
    "top",
    "touch",
    "tr",
    "uname",
    "uniq",
    "unzip",
    "uv",
    "vim",
    "wc",
    "wget",
    "xargs",
    "zip",
];

const ABBREVIATIONS = new Set(["approx", "cf", "dir", "e.g", "etc", "ext", "i.e", "vs"]);
const MAX_DESCRIPTION_LENGTH = 140;

function parseArgs(argv) {
    let source = path.join(REPOSITORY, "reference", "fig-autocomplete");
    let output = path.join(REPOSITORY, "src", "completion", "specs");
    for (let i = 0; i < argv.length; ++i) {
        if (argv[i] === "--source" && i + 1 < argv.length) {
            source = path.resolve(argv[++i]);
        } else if (argv[i] === "--output" && i + 1 < argv.length) {
            output = path.resolve(argv[++i]);
        } else {
            throw new Error(`Unknown or incomplete option: ${argv[i]}`);
        }
    }
    return { source, output };
}

registerHooks({
    resolve(specifier, context, nextResolve) {
        if (specifier.startsWith("@fig/")) {
            return { url: `fig-stub:${encodeURIComponent(specifier)}`, shortCircuit: true };
        }
        if ((specifier.startsWith("./") || specifier.startsWith("../")) && context.parentURL?.startsWith("file:")) {
            const parentDir = path.dirname(fileURLToPath(context.parentURL));
            const candidate = path.resolve(parentDir, specifier);
            if (!path.extname(candidate)) {
                if (fs.existsSync(`${candidate}.ts`)) {
                    return { url: pathToFileURL(`${candidate}.ts`).href, shortCircuit: true };
                }
                const indexTs = path.join(candidate, "index.ts");
                if (fs.existsSync(indexTs)) {
                    return { url: pathToFileURL(indexTs).href, shortCircuit: true };
                }
            }
        }
        return nextResolve(specifier, context);
    },
    load(url, context, nextLoad) {
        if (url.startsWith("fig-stub:")) {
            return {
                format: "module",
                shortCircuit: true,
                source: [
                    "const empty = () => ({});",
                    'export const filepaths = (options) => ({ template: options?.showFolders === "only" ? "folders" : "filepaths" });',
                    "export { empty as ai, empty as createVersionedSpec, empty as folders, empty as keyValue, empty as keyValueList, empty as valueList };",
                    "export default empty;",
                ].join("\n"),
            };
        }
        return nextLoad(url, context);
    },
});

function toArray(value) {
    if (value === undefined || value === null) {
        return [];
    }
    return Array.isArray(value) ? value : [value];
}

function compactName(names) {
    return names.length === 1 ? names[0] : names;
}

function shortenDescription(raw) {
    if (typeof raw !== "string") {
        return "";
    }
    let text = raw.split(/\r?\n\s*\r?\n/)[0].replace(/\s+/g, " ").trim();
    text = text.replace(/^\([^)]*\.\)\s+/, "");
    if (!text) {
        return "";
    }

    let depth = 0;
    for (let i = 0; i < text.length; ++i) {
        const ch = text[i];
        if (ch === "(" || ch === "[") {
            ++depth;
        } else if ((ch === ")" || ch === "]") && depth > 0) {
            --depth;
        } else if (depth === 0 && i >= 8 && (ch === "." || ch === "!" || ch === "?") && text[i + 1] === " ") {
            const before = text.slice(0, i);
            const lastWord = before.match(/([A-Za-z.]+)$/)?.[1]?.toLowerCase() ?? "";
            const next = text[i + 2] ?? "";
            if (!ABBREVIATIONS.has(lastWord) && /[A-Z0-9"'(\[`-]/.test(next)) {
                text = ch === "." ? before : text.slice(0, i + 1);
                break;
            }
        }
    }

    if (text.length > MAX_DESCRIPTION_LENGTH) {
        let semicolonDepth = 0;
        for (let i = 0; i < Math.min(text.length, MAX_DESCRIPTION_LENGTH); ++i) {
            const ch = text[i];
            if (ch === "(" || ch === "[") {
                ++semicolonDepth;
            } else if ((ch === ")" || ch === "]") && semicolonDepth > 0) {
                --semicolonDepth;
            } else if (semicolonDepth === 0 && i >= 16 && ch === ";" && text[i + 1] === " ") {
                text = text.slice(0, i);
                break;
            }
        }
    }

    if (text.endsWith(".") && !text.endsWith("..")) {
        text = text.slice(0, -1).trimEnd();
    }

    if (text.length > MAX_DESCRIPTION_LENGTH) {
        const cut = text.lastIndexOf(" ", MAX_DESCRIPTION_LENGTH - 1);
        text = `${text.slice(0, cut >= 40 ? cut : MAX_DESCRIPTION_LENGTH - 1).trimEnd()}…`;
    }
    return text;
}

// What was typed decides over some commands. Those that come out the same for
// any plain words are as good as fixed.
function commandForAnyWords(script) {
    const made = [["one", "two", ""], ["three", "four", "f"]].map((words) => {
        try {
            return JSON.stringify(extractCommand(script(words)));
        } catch {
            return "null";
        }
    });
    return made[0] === made[1] ? JSON.parse(made[0]) : null;
}

// Audited direct-argv read-only commands allowed in bundled specs.
// Shell pipelines and commands that may mutate state (such as `uv run`) are excluded.
// Kept in sync with CommandCompletion::allowedDynamicCommands() in src/completion/command_completion.cpp.
const ALLOWED_READONLY_COMMANDS = new Set([
    JSON.stringify(["docker-compose", "config", "--profiles"]),
    JSON.stringify(["docker-compose", "config", "--services"]),
    JSON.stringify(["git", "--no-optional-locks", "tag", "--list", "--sort=-committerdate"]),
    JSON.stringify(["go", "tool"]),
    JSON.stringify(["kubectl", "api-resources", "-o", "name"]),
    JSON.stringify(["kubectl", "config", "get-clusters"]),
    JSON.stringify(["kubectl", "config", "get-contexts", "-o", "name"]),
    JSON.stringify(["kubectl", "get", "clusterroles", "-o", "custom-columns=:.metadata.name"]),
    JSON.stringify(["kubectl", "get", "deployments", "-o", "custom-columns=:.metadata.name"]),
    JSON.stringify(["kubectl", "get", "nodes", "-o", "custom-columns=:.metadata.name"]),
    JSON.stringify(["kubectl", "get", "pods", "--field-selector=status.phase=Running", "-o", "name"]),
    JSON.stringify(["kubectl", "get", "roles", "-o", "custom-columns=:.metadata.name"]),
    JSON.stringify(["rustc", "--print", "target-list"]),
    JSON.stringify(["sysctl", "-A", "-N"]),
]);

function extractCommand(script) {
    let command = null;
    if (typeof script === "function") {
        command = commandForAnyWords(script);
    } else if (Array.isArray(script)) {
        command = script.every((part) => typeof part === "string") && script.length > 0 && script[0].length > 0
            ? script
            : null;
    } else if (script && typeof script === "object" && typeof script.command === "string" && script.command.length > 0) {
        const args = toArray(script.args);
        if (args.every((part) => typeof part === "string")) {
            command = [script.command, ...args];
        }
    }
    return command && ALLOWED_READONLY_COMMANDS.has(JSON.stringify(command)) ? command : null;
}

function isLineSplitPostProcess(postProcess) {
    if (typeof postProcess !== "function") {
        return false;
    }
    const probes = [
        ["muxora_probe_one", "muxora-probe.two"],
        ["third/item:4", "* star_line"],
    ];
    const savedError = console.error;
    console.error = () => {};
    try {
        for (const expected of probes) {
            const out = postProcess(expected.join("\n"), ["cmd", ""]);
            if (!Array.isArray(out) || out.length !== expected.length) {
                return false;
            }
            for (let i = 0; i < expected.length; ++i) {
                const item = out[i];
                const name = typeof item === "string" ? item : item?.name;
                if (name !== expected[i]) {
                    return false;
                }
                if (item && typeof item === "object" && item.insertValue !== undefined && item.insertValue !== name) {
                    return false;
                }
            }
        }
        return true;
    } catch {
        return false;
    } finally {
        console.error = savedError;
    }
}

function convertArg(arg, allowIsCommand) {
    if (!arg || typeof arg !== "object" || typeof arg === "function") {
        return null;
    }

    let files = false;
    let folders = false;
    const consumeTemplates = (template) => {
        for (const item of toArray(template)) {
            if (item === "filepaths") {
                files = true;
            } else if (item === "folders") {
                folders = true;
            }
        }
    };
    consumeTemplates(arg.template);

    const commands = [];
    const seenCommands = new Set();
    for (const generator of toArray(arg.generators)) {
        if (!generator || typeof generator !== "object") {
            continue;
        }
        consumeTemplates(generator.template);
        if (typeof generator.custom === "function") {
            continue;
        }
        const splitsLines =
            ((generator.splitOn === "\n" || generator.splitOn === "\r\n") && typeof generator.postProcess !== "function") ||
            isLineSplitPostProcess(generator.postProcess);
        if (!splitsLines) {
            continue;
        }
        const command = extractCommand(generator.script);
        if (command) {
            const key = JSON.stringify(command);
            if (!seenCommands.has(key)) {
                seenCommands.add(key);
                commands.push(command);
            }
        }
    }

    const values = [];
    const seenValues = new Set();
    for (const suggestion of toArray(arg.suggestions)) {
        if (typeof suggestion === "string") {
            if (suggestion && !seenValues.has(suggestion)) {
                seenValues.add(suggestion);
                values.push(suggestion);
            }
            continue;
        }
        if (!suggestion || typeof suggestion !== "object") {
            continue;
        }
        if (typeof suggestion.insertValue === "string" && suggestion.insertValue.startsWith("{cursor}")) {
            continue;
        }
        const description = shortenDescription(suggestion.description);
        const hidden = suggestion.hidden === true;
        for (const name of toArray(suggestion.name)) {
            if (typeof name !== "string" || !name || seenValues.has(name)) {
                continue;
            }
            seenValues.add(name);
            if (!description && !hidden) {
                values.push(name);
            } else {
                const entry = { name };
                if (description) {
                    entry.description = description;
                }
                if (hidden) {
                    entry.hidden = true;
                }
                values.push(entry);
            }
        }
    }

    const result = {};
    if (arg.isOptional === true) {
        result.optional = true;
    }
    if (arg.isVariadic === true) {
        result.variadic = true;
    }
    if (arg.optionsCanBreakVariadicArg === false) {
        result.noOptionBreak = true;
    }
    if (allowIsCommand && arg.isCommand === true) {
        result.isCommand = true;
    }
    if (values.length > 0) {
        result.values = values;
    }
    if (files) {
        result.files = true;
    }
    if (folders) {
        result.folders = true;
    }
    if (commands.length > 0) {
        result.commands = commands;
    }
    return result;
}

function convertOption(option) {
    if (!option || typeof option !== "object") {
        return null;
    }
    const names = [...new Set(toArray(option.name).filter((n) => typeof n === "string" && n.length > 0))];
    if (names.length === 0) {
        return null;
    }

    const result = { name: compactName(names) };
    const description = shortenDescription(option.description);
    if (description) {
        result.description = description;
    }
    if (option.hidden === true) {
        result.hidden = true;
    }
    if (option.isPersistent === true) {
        result.persistent = true;
    }
    if (option.isRepeatable === true) {
        result.repeatable = true;
    } else if (typeof option.isRepeatable === "number" && Number.isInteger(option.isRepeatable) && option.isRepeatable > 1) {
        result.repeatable = option.isRepeatable;
    }
    if (
        option.requiresEquals === true ||
        option.requiresSeparator === true ||
        (typeof option.requiresSeparator === "string" && option.requiresSeparator.length > 0)
    ) {
        result.requiresSeparator = true;
    }
    const exclusiveOn = [
        ...new Set(toArray(option.exclusiveOn).filter((s) => typeof s === "string" && s.length > 0 && !names.includes(s))),
    ];
    if (exclusiveOn.length > 0) {
        result.exclusiveOn = exclusiveOn;
    }
    const args = toArray(option.args)
        .map((a) => convertArg(a, false))
        .filter(Boolean);
    if (args.length > 0) {
        result.args = args;
    }
    return result;
}

function convertSubcommand(spec, isRoot, allowedSpecs) {
    if (!spec || typeof spec !== "object" || typeof spec === "function") {
        return null;
    }
    let merged = spec;
    if (spec.loadSpec && typeof spec.loadSpec === "object" && !Array.isArray(spec.loadSpec)) {
        merged = {
            ...spec.loadSpec,
            ...spec,
            subcommands: spec.subcommands ?? spec.loadSpec.subcommands,
            options: spec.options ?? spec.loadSpec.options,
            args: spec.args ?? spec.loadSpec.args,
        };
    }

    const names = [...new Set(toArray(merged.name).filter((n) => typeof n === "string" && n.length > 0))];
    if (names.length === 0) {
        return null;
    }

    const result = { name: compactName(names) };
    if (!isRoot) {
        const description = shortenDescription(merged.description);
        if (description) {
            result.description = description;
        }
        if (merged.hidden === true) {
            result.hidden = true;
        }
    }
    if (typeof merged.loadSpec === "string" && allowedSpecs.has(merged.loadSpec)) {
        result.loadSpec = merged.loadSpec;
    }
    if (merged.parserDirectives && typeof merged.parserDirectives === "object") {
        if (merged.parserDirectives.flagsArePosixNoncompliant === true) {
            result.nonPosixFlags = true;
        }
        if (merged.parserDirectives.optionsMustPrecedeArguments === true) {
            result.optionsBeforeArgs = true;
        }
        const separators = [
            ...new Set(toArray(merged.parserDirectives.optionArgSeparators).filter((s) => typeof s === "string" && s.length > 0)),
        ];
        if (separators.length > 0 && !(separators.length === 1 && separators[0] === "=")) {
            result.separators = separators;
        }
    }

    const subcommands = toArray(merged.subcommands)
        .map((sub) => convertSubcommand(sub, false, allowedSpecs))
        .filter(Boolean);
    if (subcommands.length > 0) {
        result.subcommands = subcommands;
    }

    const options = toArray(merged.options).map(convertOption).filter(Boolean);
    if (options.length > 0) {
        result.options = options;
    }

    const args = toArray(merged.args)
        .map((a) => convertArg(a, true))
        .filter(Boolean);
    if (args.length > 0) {
        result.args = args;
    }
    return result;
}

async function main() {
    const { source, output } = parseArgs(process.argv.slice(2));
    const srcDir = path.join(source, "src");
    if (!fs.existsSync(srcDir)) {
        throw new Error(`Fig autocomplete src/ directory not found: ${srcDir}`);
    }

    const allowedSpecs = new Set(COMMANDS);
    const outputs = [];
    for (const command of COMMANDS) {
        const directFile = path.join(srcDir, `${command}.ts`);
        const indexFile = path.join(srcDir, command, "index.ts");
        const entryFile = fs.existsSync(directFile) ? directFile : indexFile;
        if (!fs.existsSync(entryFile)) {
            throw new Error(`Missing Fig spec for '${command}': ${directFile}`);
        }

        const mod = await import(pathToFileURL(entryFile).href);
        const rawSpec = typeof mod.default === "function" ? null : mod.default;
        const converted = convertSubcommand(rawSpec, true, allowedSpecs);
        if (!converted) {
            throw new Error(`Spec '${command}' could not be represented as static JSON`);
        }
        converted.name = command;
        outputs.push({ command, json: `${JSON.stringify(converted)}\n` });
    }

    fs.mkdirSync(output, { recursive: true });
    let totalBytes = 0;
    for (const { command, json } of outputs) {
        const destination = path.join(output, `${command}.json`);
        fs.writeFileSync(destination, json, "utf8");
        const bytes = Buffer.byteLength(json, "utf8");
        totalBytes += bytes;
        console.log(`${command.padEnd(18)} ${String(bytes).padStart(8)} B`);
    }
    console.log(`${"TOTAL".padEnd(18)} ${String(totalBytes).padStart(8)} B (${COMMANDS.length} commands)`);

    const extra = fs
        .readdirSync(output)
        .filter((entry) => entry.endsWith(".json") && !allowedSpecs.has(entry.slice(0, -5)))
        .sort();
    if (extra.length > 0) {
        console.warn(`Extra JSON files in ${output} (left untouched): ${extra.join(", ")}`);
    }
}

await main();
