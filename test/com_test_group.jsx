// 用 Illustrator 的 COM / doJavaScript 跑：验证“选中群组 -> 自动展开 -> 重新分组”
// 结果写到 R:/TEMP/sg_com_test.txt
$.global.SG_NO_AUTORUN = true;
var LOG = "R:/TEMP/sg_com_test.txt";

function w(s) {
    var f = new File(LOG);
    f.encoding = "UTF-8";
    f.open("a");
    f.writeln(s);
    f.close();
}

var msgs = [];
try { $.global.alert = function (m) { msgs.push(m); }; } catch (e) { }

var out = [];
out.push("---- run " + (new Date()).toString() + " ----");

try {
    $.evalFile("D:/AI2023插件开发/AiSmartGroup/script/SmartGroup.jsx");
    $.global.SG_NO_AUTORUN = true;
    out.push("jsx loaded, version=" + SG_VERSION);

    var doc = app.documents.add(DocumentColorSpace.RGB);

    function mk(top, left, w2, h2) {
        var r = doc.pathItems.rectangle(top, left, w2, h2);
        r.filled = true;
        r.stroked = true;
        var c = new RGBColor(); c.red = 40; c.green = 170; c.blue = 120;
        r.fillColor = c;
        return r;
    }

    // 两对互相重叠的方块
    var a1 = mk(0, 0, 100, 100);
    var a2 = mk(40, 50, 100, 100);
    var a3 = mk(0, 300, 100, 100);
    var a4 = mk(40, 350, 100, 100);

    doc.selection = null;
    var arr = [a1, a2, a3, a4];
    doc.selection = arr;
    app.executeMenuCommand("group");

    out.push("after group: top-level groupItems=" + doc.groupItems.length);
    var g0 = doc.groupItems[0];
    out.push("group children=" + g0.pageItems.length);

    // 模拟用户：选中这个群组
    doc.selection = null;
    doc.selection = [g0];

    var got = SGCollectSelection(doc);
    out.push("collect: all=" + got.all.length + " top=" + got.items.length +
             " expandedDepth=" + got.expandedDepth +
             " expandedRoot=" + (got.expandedRoot ? "yes" : "no"));

    SGDoGroup(doc, { tol: 1, unit: "mm", sameLayer: true, selectResult: true, showReport: false });

    out.push("result: top-level groupItems=" + doc.groupItems.length +
             " pathItems=" + doc.pathItems.length);
    for (var i = 0; i < doc.groupItems.length; i++) {
        out.push("  group[" + i + "] children=" + doc.groupItems[i].pageItems.length);
    }
    for (var m = 0; m < msgs.length; m++) out.push("alert: " + msgs[m].replace(/\n/g, " | "));

    doc.close(SaveOptions.DONOTSAVECHANGES);
} catch (e) {
    out.push("ERROR: " + e + " (line " + e.line + ")");
    try { app.activeDocument.close(SaveOptions.DONOTSAVECHANGES); } catch (e2) { }
}

for (var k = 0; k < out.length; k++) w(out[k]);
"done";
