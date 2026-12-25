
import fs from 'node:fs';
const dir = new URL('../AMISCE-Workbench/profiles/48120C7B/', import.meta.url);
const allStores = new Map();
const selected = [];
const baseline = new Map();
for (const name of ['IntelSetup', 'ProcMitAttrib']) {
    const text = fs.readFileSync(new URL('../' + name + '-live.txt', import.meta.url), 'utf8');
    const hex = text.replace(/\r/g, '').split(/Variable Data\n/)[1].trim().replace(/\s+/g, '');
    if (!/^(?:[0-9a-f]{2})+$/i.test(hex)) throw new Error('Invalid export ' + name);
    baseline.set(name, Buffer.from(hex, 'hex'));
}
for (const source of ['setup', 'chipset']) {
    const text = fs.readFileSync(new URL(source + '.en-US.ifr.txt', dir), 'utf8');
    const records = text.split(/\r?\n/).reduce((rows, line) => {
        if (!/^\t/.test(line) && rows.length) rows[rows.length - 1] += ' ' + line.trim();
        else rows.push(line.trimEnd());
        return rows;
    }, []);
    const stores = new Map();
    const byId = new Map();
    const views = [];
    let active = [];
    let title = '';
    for (let i = 0; i < records.length; ++i) {
        const line = records[i];
        const indent = line.match(/^\t*/)[0].length;
        const store = line.match(/VarStore Guid: ([\da-f-]+), VarStoreId: (0x[\da-f]+), Size: (0x[\da-f]+), Name: "([^"]+)"/i);
        if (store) {
            const [, guid, id, size, name] = store;
            if (!allStores.has(name + guid)) allStores.set(name + guid, { name, guid, size: Number(size), index: allStores.size });
            stores.set(Number(id), allStores.get(name + guid));
        }
        const form = line.match(/Form FormId: 0x[\da-f]+, Title: "([^"]*)"/i);
        if (form) { title = form[1]; active = []; }
        active = active.filter(rule => rule.indent < indent);
        const condition = line.trim().match(/^(SuppressIf|GrayOutIf|DisableIf)$/);
        if (condition) {
            const ops = [];
            for (let j = i + 1; records[j]?.match(/^\t*/)[0].length > indent; ++j) {
                const op = records[j].trim();
                if (/^(?:End|SuppressIf|GrayOutIf|DisableIf)\b|Prompt:/.test(op)) break;
                ops.push(op);
            }
            active.push({ indent, kind: condition[1], ops });
        }
        const q = line.match(/Prompt: "([^"]*)".*?QuestionId: (0x[\da-f]+), VarStoreId: (0x[\da-f]+)(?:, VarOffset: (0x[\da-f]+))?/i);
        if (!q) continue;
        const [, prompt, id, sid, offset] = q;
        const bits = line.match(/, Size: (8|16|32|64)\b/);
        const width = bits ? Number(bits[1]) / 8 : /CheckBox Prompt:/.test(line) ? 1 : 0;
        const item = { source, title, prompt, id: Number(id), store: stores.get(Number(sid)), offset: Number(offset), width, rules: active.slice() };
        byId.set(item.id, item);
        const terms = /overclock|turbo|ratio|bclk|base clock|icc|dmi\/peg|cpu core|cpu clock|speedstep|frequency|voltage|power limit|current limit|vrin|pll|gearing|gear ratio|ring clock|uncore|clock generator|multiplier/i;
        if (prompt && (terms.test(prompt) || /Advanced (Frequency|CPU Core|Voltage|Memory) Settings|Override ICC Clock Enables|Server ME General Configuration/i.test(title))) views.push(item);
    }
    // Iterating the growing list includes dependencies of dependencies.
    const included = new Set(views);
    for (const item of views) {
        for (const rule of item.rules) {
            rule.ids = [...new Set([...rule.ops.join(' ').matchAll(/(?:QuestionId|QuestionId1|QuestionId2|OtherQuestionId): 0x([\da-f]+)/gi)].map(m => parseInt(m[1],16)))];
            for (const id of rule.ids) {
                const parent = byId.get(id);
                if (parent && !included.has(parent)) {
                    included.add(parent);
                    views.push(parent);
                }
            }
        }
    }
    selected.push(...views);
}
const liveStores = [...allStores.values()].filter(store => selected.some(item => item.store === store && item.width && item.offset + item.width <= store.size));
function w(s) { return 'L' + JSON.stringify(s.replace(/[^ -~]/g,'?')); }
function guidInit(guid) {
    const [a,b,c,d,e] = guid.split('-');
    return '{0x'+a+', 0x'+b+', 0x'+c+', {'+(d+e).match(/../g).map(x=>'0x'+x).join(', ')+'}}';
}

const indexByKey = new Map(selected.map((q, i) => [q.source + ':' + q.id, i]));
function compileOps(source, ops) {
    const tokens = [];
    const ref = id => tokens.push(['EXPR_QUESTION', indexByKey.get(source + ':' + Number(id)) ?? -1]);
    const value = n => tokens.push(['EXPR_VALUE', n]);
    const opcodes = {
        Not: 'EXPR_NOT', And: 'EXPR_AND', Or: 'EXPR_OR', Equal: 'EXPR_EQ',
        NotEqual: 'EXPR_NE', GreaterThan: 'EXPR_GT', GreaterEqual: 'EXPR_GE',
        LessThan: 'EXPR_LT', LessEqual: 'EXPR_LE'
    };
    for (const op of ops) {
        let m;
        if ((m = op.match(/^EqIdVal QuestionId: (0x[\da-f]+), Value: (0x[\da-f]+)$/i))) {
            ref(m[1]); value(m[2]); tokens.push(['EXPR_EQ', 0]);
        } else if ((m = op.match(/^EqIdId QuestionId: (0x[\da-f]+), OtherQuestionId: (0x[\da-f]+)$/i))) {
            ref(m[1]); ref(m[2]); tokens.push(['EXPR_EQ', 0]);
        } else if ((m = op.match(/^QuestionRef1 QuestionId: (0x[\da-f]+)$/i))) {
            ref(m[1]);
        } else if ((m = op.match(/^Uint(?:8|16|32|64) Value: (0x[\da-f]+)$/i))) {
            value(m[1]);
        } else if (op === 'True' || op === 'False') {
            value(op === 'True' ? 1 : 0);
        } else if (Object.hasOwn(opcodes, op)) {
            tokens.push([opcodes[op], 0]);
        } else {
            return [['EXPR_UNKNOWN', 0]];
        }
    }
    return tokens.length ? tokens : [['EXPR_UNKNOWN', 0]];
}
let header = '/* Generated by BuildClockCatalog.mjs from the checked-in F23c IFR and saved variable exports. */\n';
header += 'static const CatalogStore catalog_stores[] = {\n';
for (const store of liveStores) header += '    {'+w(store.name)+', '+guidInit(store.guid)+', 0x'+store.size.toString(16)+'},\n';
header += '};\n';

const rules = [];
const questionRules = new Map();
for (const q of selected) {
    questionRules.set(q, rules.length);
    for (const rule of q.rules) {
        const index = rules.length;
        const tokens = compileOps(q.source, rule.ops);
        const ids = rule.ids ?? [];
        const refs = ids.map(id => '{0x'+id.toString(16)+', '+(indexByKey.get(q.source + ':' + id) ?? -1)+'}');
        header += 'static const ExprToken ops_'+index+'[] = {'+
                  tokens.map(t=>'{'+t[0]+', '+(t[1] === -1 ? 'UINT64_MAX' : t[1]+'ULL')+'}').join(', ')+'};\n';
        if (refs.length) header += 'static const RuleReference refs_'+index+'[] = {'+refs.join(', ')+'};\n';
        rules.push('    {'+w(rule.kind+' '+rule.ops.join(' '))+', ops_'+index+', '+tokens.length+', '+
                   (refs.length ? 'refs_'+index : 'NULL')+', '+refs.length+'},\n');
    }
}
header += 'static const CatalogRule catalog_rules[] = {\n'+rules.join('')+'};\n';
header += 'static const CatalogQuestion catalog_questions[] = {\n';

for (const q of selected) {
    const idx = liveStores.indexOf(q.store);
    const readable = idx >= 0 && q.width && q.offset + q.width <= q.store.size;
    const old = readable ? baseline.get(q.store.name) : null;
    let prior = '0';
    if (old && q.offset + q.width <= old.length) prior = '0x'+Buffer.from(old.subarray(q.offset,q.offset+q.width)).reverse().toString('hex')+'ULL';
    header += '    {'+[w(q.source),w(q.title),w(q.prompt||'(rule input)'), '0x'+q.id.toString(16), readable ? idx : -1, readable ? q.offset : 0, readable ? q.width : 0, prior, old && q.offset + q.width <= old.length ? 1 : 0, questionRules.get(q), q.rules.length].join(', ')+'},\n';
}
header += '};\n';
fs.writeFileSync(new URL('ClockCatalog.h', import.meta.url), header);
console.log(selected.length + ' questions in ' + liveStores.map(x=>x.name).join(', '));
