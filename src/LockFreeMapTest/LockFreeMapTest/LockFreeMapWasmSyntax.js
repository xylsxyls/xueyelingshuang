'use strict';

// 两个 Wasm 诊断入口共用语法树，避免把注释、字符串或对象属性当作待改写代码。
const path = require('node:path');

/** 解析未压缩名称的 Emscripten 普通脚本，返回按源位置排列的语法节点。
 * 输入仅作为文本解析，不加载或执行。使用工具链自带的 acorn。
 */
function ScriptNodes(source) {
    const root = process.env.EMSDK;
    const paths = root ? [path.join(root, 'upstream', 'emscripten'), __dirname] : [__dirname];
    const acorn = require(require.resolve('acorn', {paths}));
    const pending = [acorn.parse(source, {ecmaVersion: 'latest', allowHashBang: true})];
    const nodes = [];
    while (pending.length !== 0) {
        const node = pending.pop();
        nodes.push(node);
        for (const field of Object.values(node)) {
            if (Array.isArray(field)) {
                for (const item of field) {
                    if (item && item.type) { pending.push(item); }
                }
            } else if (field && field.type) {
                pending.push(field);
            }
        }
    }
    return nodes.sort((a, b) => a.start - b.start);
}

/** 从左至右应用不重叠的文本替换，输出还须通过语法检查。
 * 每项给出原文起止位置和替换文本，起止相等表示插入。
 */
function ApplyChanges(source, edits) {
    const parts = [];
    let offset = 0;
    for (const {start, end, text} of edits) {
        if (start < offset || start > end || end > source.length) {
            throw new Error('诊断代码替换范围错误');
        }
        parts.push(source.slice(offset, start), text);
        offset = end;
    }
    parts.push(source.slice(offset));
    const result = parts.join('');
    new (require('node:vm').Script)(result);
    return result;
}

/** 检查必需的顶层声明、禁止绑定的名称及不可改写的包装函数。
 * 仅处理普通胶水脚本的静态名称，不解析运行时属性别名。
 */
function CheckBindings(nodes, required, forbidden, fixed) {
    const globals = new Set(nodes[0].body);
    const found = new Set();
    // 遍历声明的绑定部分，忽略初始化表达式和对象属性键。
    function CheckPattern(pattern, top, writing) {
        if (!pattern) { return; }
        switch (pattern.type) {
        case 'Identifier':
            if (forbidden.has(pattern.name) || (writing && fixed.has(pattern.name))) {
                throw new Error('不允许覆盖诊断依赖 ' + pattern.name);
            }
            if (!writing && required.has(pattern.name)) {
                if (!top || found.has(pattern.name)) { throw new Error('不能安全改写同名绑定 ' + pattern.name); }
                found.add(pattern.name);
            }
            break;
        case 'AssignmentPattern': CheckPattern(pattern.left, false, writing); break;
        case 'RestElement': CheckPattern(pattern.argument, false, writing); break;
        case 'ArrayPattern':
            for (const item of pattern.elements) { CheckPattern(item, false, writing); }
            break;
        case 'ObjectPattern':
            for (const item of pattern.properties) { CheckPattern(item.type === 'RestElement' ? item : item.value, false, writing); }
            break;
        case 'MemberExpression':
            if (pattern.object.name === 'globalThis') {
                const name = pattern.computed ? pattern.property.value : pattern.property.name;
                if (fixed.has(name) || forbidden.has(name)) {
                    throw new Error('不允许覆盖全局诊断依赖 ' + name);
                }
            }
            break;
        default: throw new Error('不支持的变量绑定');
        }
    }
    for (const node of nodes) {
        if (node.type === 'VariableDeclaration') {
            for (const item of node.declarations) { CheckPattern(item.id, globals.has(node)); }
        } else if (node.params) {
            CheckPattern(node.id, globals.has(node));
            for (const item of node.params) { CheckPattern(item, false); }
        } else if (node.type === 'CatchClause') {
            CheckPattern(node.param, false);
        } else if (node.type === 'ClassDeclaration' || node.type === 'ClassExpression') {
            CheckPattern(node.id, false);
        } else if (node.type === 'AssignmentExpression' || node.type === 'UpdateExpression') {
            CheckPattern(node.left || node.argument, false, true);
        } else if ((node.type === 'ForInStatement' || node.type === 'ForOfStatement') && node.left.type !== 'VariableDeclaration') {
            CheckPattern(node.left, false, true);
        } else if (node.type === 'WithStatement') {
            throw new Error('不支持动态作用域');
        }
    }
    if (found.size !== required.size) { throw new Error('缺少诊断依赖的顶层声明'); }
}

module.exports = {ScriptNodes, CheckBindings, ApplyChanges};