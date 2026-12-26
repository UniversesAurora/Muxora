#include "layout_model_p.hpp"

#include <window_system/tab_strip_limits.hpp>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonValue>

#include <cmath>
#include <utility>

namespace window_system {
namespace {

QString uuidText(QUuid id) { return id.toString(QUuid::WithoutBraces); }
QJsonValue treeJson(const LayoutTree& tree)
{
    if (!tree) return QJsonValue(QJsonValue::Null);
    QJsonObject result{{"id", uuidText(tree->id)}};
    if (tree->isLeaf()) result.insert("itemId", uuidText(tree->itemId));
    else {
        result.insert("orientation", tree->orientation == Qt::Horizontal ? "horizontal" : "vertical");
        result.insert("ratio", tree->ratio);
        result.insert("first", treeJson(tree->first));
        result.insert("second", treeJson(tree->second));
    }
    return result;
}

QString locationText(GroupLocation location)
{
    switch (location) {
    case GroupLocation::Central: return "central";
    case GroupLocation::Pinned: return "pinned";
    case GroupLocation::AutoHide: return "autoHide";
    }
    return {};
}

QJsonObject peekPolicyJson(const PeekSizePolicy& size)
{
    QJsonObject object;
    if (size.width) object.insert("width", *size.width);
    if (size.height) object.insert("height", *size.height);
    return object;
}

OperationResult readPeekPolicy(const QJsonValue& value, PeekSizePolicy& policy)
{
    if (!value.isObject()) return failure(QCoreApplication::translate("WindowSystem", "A directional peek size must be an object."));
    const auto object = value.toObject();
    for (const auto& key : object.keys())
        if (key != "width" && key != "height") return failure(QCoreApplication::translate("WindowSystem", "A directional peek size has an unknown axis."));
    for (const auto* key : {"width", "height"}) {
        if (!object.contains(QLatin1String(key))) continue;
        const auto dimension = object.value(QLatin1String(key));
        const auto number = dimension.toDouble();
        const auto minimum = QLatin1String(key) == QLatin1String("width") ? minimumPeekWidth : minimumPeekHeight;
        if (!dimension.isDouble() || !std::isfinite(number) || number < minimum
            || number > maximumSize || std::floor(number) != number)
            return failure(QCoreApplication::translate("WindowSystem", "Directional peek dimensions must be bounded integers."));
        if (QLatin1String(key) == QLatin1String("width")) policy.width = int(number);
        else policy.height = int(number);
    }
    return success();
}

class JsonReader {
public:
    QString error;
    int nodeCount = 0;

    QUuid id(const QJsonObject& object, const char* key, bool nullable = false)
    {
        const auto value = object.value(QLatin1String(key));
        if (!value.isString()) {
            fail(QCoreApplication::translate("WindowSystem", "Field %1 must be a UUID string.").arg(QLatin1String(key)));
            return {};
        }
        const QUuid result(value.toString());
        if (result.isNull() && (!nullable || !value.toString().isEmpty()))
            fail(QCoreApplication::translate("WindowSystem", "Field %1 contains an invalid UUID.").arg(QLatin1String(key)));
        return result;
    }

    QVector<QUuid> ids(const QJsonObject& object, const char* key)
    {
        QVector<QUuid> result;
        const auto value = object.value(QLatin1String(key));
        if (!value.isArray() || value.toArray().size() > maximumRecords) {
            fail(QCoreApplication::translate("WindowSystem", "Field %1 must be a bounded UUID array.").arg(QLatin1String(key)));
            return result;
        }
        for (const auto& item : value.toArray()) {
            if (!item.isString() || QUuid(item.toString()).isNull()) {
                fail(QCoreApplication::translate("WindowSystem", "Field %1 contains an invalid UUID.").arg(QLatin1String(key)));
                return {};
            }
            result.append(QUuid(item.toString()));
        }
        return result;
    }

    LayoutTree tree(const QJsonValue& value, int depth = 0)
    {
        if (value.isNull()) return {};
        if (!value.isObject() || depth > maximumTreeDepth || ++nodeCount > maximumRecords) {
            fail(QCoreApplication::translate("WindowSystem", "A layout tree is malformed or exceeds the resource limit."));
            return {};
        }
        const auto object = value.toObject();
        LayoutNode node;
        node.id = id(object, "id");
        if (object.contains("itemId")) {
            if (object.contains("first") || object.contains("second"))
                fail(QCoreApplication::translate("WindowSystem", "A leaf cannot also contain children."));
            node.itemId = id(object, "itemId");
        } else {
            const auto orientation = object.value("orientation").toString();
            if (orientation != "horizontal" && orientation != "vertical")
                fail(QCoreApplication::translate("WindowSystem", "A split has an invalid orientation."));
            node.orientation = orientation == "horizontal" ? Qt::Horizontal : Qt::Vertical;
            if (!object.value("ratio").isDouble()) fail(QCoreApplication::translate("WindowSystem", "A split ratio must be numeric."));
            node.ratio = object.value("ratio").toDouble();
            node.first = tree(object.value("first"), depth + 1);
            node.second = tree(object.value("second"), depth + 1);
            if (!node.first || !node.second) fail(QCoreApplication::translate("WindowSystem", "A split needs two children."));
        }
        return std::make_shared<LayoutNode>(std::move(node));
    }

    void fail(QString message) { if (error.isEmpty()) error = std::move(message); }
};

QJsonArray idArray(const QVector<QUuid>& ids)
{
    QJsonArray result;
    for (auto id : ids) result.append(uuidText(id));
    return result;
}

} // namespace

QJsonObject LayoutModel::toJson() const
{
    QJsonArray windows;
    QJsonArray groups;
    QJsonArray tabs;
    for (auto windowId : windowOrder_) {
        const auto& record = windows_[windowId];
        QJsonObject windowObject{{"id", uuidText(record.id)}, {"familyId", uuidText(record.familyId)},
            {"kind", record.kind == WindowKind::Workbench ? "workbench" : "floating"},
            {"central", treeJson(record.central)}, {"edgeGroups", idArray(record.edgeGroups)},
            {"activeGroup", record.activeGroup.isNull() ? QString{} : uuidText(record.activeGroup)}};
        QJsonArray pinned;
        for (const auto& tree : record.pinnedLayouts) pinned.append(treeJson(tree));
        windowObject.insert("pinnedLayouts", pinned);
        QJsonArray remembered;
        bool hasRemembered = false;
        for (const auto& tree : record.pinnedRestoreLayouts) { remembered.append(treeJson(tree)); hasRemembered |= bool(tree); }
        if (hasRemembered) windowObject.insert("pinnedRestoreLayouts", remembered);
        windows.append(windowObject);
        auto orderedGroups = centralGroups(windowId);
        orderedGroups += record.edgeGroups;
        for (auto groupId : orderedGroups) {
            const auto& groupRecord = groups_[groupId];
            groups.append(QJsonObject{{"id", uuidText(groupRecord.id)}, {"windowId", uuidText(groupRecord.windowId)},
                {"location", locationText(groupRecord.location)}, {"edge", edgeText(groupRecord.edge)},
                {"tabs", idArray(groupRecord.tabs)}, {"stickyTabs", groupRecord.stickyTabs},
                {"activeTab", uuidText(groupRecord.activeTab)}, {"edgeExtent", groupRecord.edgeExtent},
                {"tabStripWidth", groupRecord.tabStripWidth}, {"tabStripIconsOnly", groupRecord.tabStripIconsOnly},
                {"name", groupRecord.name}, {"folders", [&] {
                    QJsonArray folders;
                    for (const auto& folder : groupRecord.folders)
                        folders.append(QJsonObject{{"id", uuidText(folder.id)}, {"name", folder.name}, {"colorId", folder.colorId}, {"icon", folder.icon},
                                                   {"collapsed", folder.collapsed}});
                    return folders;
                }()}});
            for (auto tabId : groupRecord.tabs) {
                const auto& tabRecord = tabs_[tabId];
                QJsonObject tabObject{{"id", uuidText(tabRecord.id)}, {"title", tabRecord.title},
                    {"panes", treeJson(tabRecord.panes)}, {"activePane", uuidText(tabRecord.activePane)}};
                tabObject.insert("colorId", tabRecord.colorId);
                if (!tabRecord.folder.isNull()) tabObject.insert("folder", uuidText(tabRecord.folder));
                tabObject.insert("openedOrder", double(tabRecord.openedOrder));
                tabObject.insert("visitedOrder", double(tabRecord.visitedOrder));
                if (const auto& size = tabRecord.verticalPeekSize)
                    tabObject.insert("verticalPeekSize", peekPolicyJson(*size));
                if (const auto& size = tabRecord.horizontalPeekSize)
                    tabObject.insert("horizontalPeekSize", peekPolicyJson(*size));
                if (const auto& saved = tabRecord.pinnedPosition) {
                    tabObject.insert("pinnedPosition", QJsonObject{{"window", uuidText(saved->window)},
                        {"group", uuidText(saved->group)}, {"edge", edgeText(saved->edge)},
                        {"groupIndex", saved->groupIndex}, {"tabIndex", saved->tabIndex}, {"extent", saved->extent}});
                }
                tabs.append(tabObject);
            }
        }
    }
    return QJsonObject{{"schemaVersion", 1}, {"windows", windows}, {"groups", groups}, {"tabs", tabs},
        {"orderCounter", double(orderCounter_)}};
}
OperationResult LayoutModel::fromJson(const QJsonObject& json)
{
    if (!json.value("schemaVersion").isDouble() || json.value("schemaVersion").toDouble() != 1.0)
        return failure(QCoreApplication::translate("WindowSystem", "Unsupported layout schema version."));
    for (const auto* key : {"windows", "groups", "tabs"})
        if (!json.value(QLatin1String(key)).isArray() || json.value(QLatin1String(key)).toArray().size() > maximumRecords)
            return failure(QCoreApplication::translate("WindowSystem", "Layout records must be bounded arrays."));
    LayoutModel candidate;
    JsonReader reader;
    const auto counter = json.value("orderCounter");
    if (!counter.isDouble() || counter.toDouble() < 0 || counter.toDouble() > double(maximumTabOrder)
        || std::floor(counter.toDouble()) != counter.toDouble()) return failure(QCoreApplication::translate("WindowSystem", "Invalid ordering counter."));
    candidate.orderCounter_ = quint64(counter.toDouble());
    for (const auto& value : json.value("windows").toArray()) {
        if (!value.isObject()) return failure(QCoreApplication::translate("WindowSystem", "A window record must be an object."));
        const auto object = value.toObject();
        WindowRecord record;
        record.id = reader.id(object, "id");
        record.familyId = reader.id(object, "familyId");
        const auto kind = object.value("kind").toString();
        if (kind != "workbench" && kind != "floating") reader.fail(QCoreApplication::translate("WindowSystem", "Invalid window kind."));
        record.kind = kind == "workbench" ? WindowKind::Workbench : WindowKind::Floating;
        record.central = reader.tree(object.value("central"));
        record.edgeGroups = reader.ids(object, "edgeGroups");
        const auto layouts = object.value("pinnedLayouts");
        if (!layouts.isArray() || layouts.toArray().size() != 4)
            return failure(QCoreApplication::translate("WindowSystem", "Pinned layouts must contain exactly four side trees."));
        for (int index = 0; index < 4; ++index)
            record.pinnedLayouts[size_t(index)] = reader.tree(layouts.toArray()[index]);
        if (object.contains("pinnedRestoreLayouts")) {
            const auto remembered = object.value("pinnedRestoreLayouts");
            if (!remembered.isArray() || remembered.toArray().size() != 4)
                return failure(QCoreApplication::translate("WindowSystem", "Dormant pinned layouts must contain exactly four side trees."));
            for (int index = 0; index < 4; ++index)
                record.pinnedRestoreLayouts[size_t(index)] = reader.tree(remembered.toArray()[index]);
        }
        record.activeGroup = reader.id(object, "activeGroup", true);
        if (candidate.windows_.contains(record.id)) reader.fail(QCoreApplication::translate("WindowSystem", "Duplicate window identity."));
        candidate.windows_.insert(record.id, record);
        candidate.windowOrder_.append(record.id);
    }
    for (const auto& value : json.value("groups").toArray()) {
        if (!value.isObject()) return failure(QCoreApplication::translate("WindowSystem", "A group record must be an object."));
        const auto object = value.toObject();
        GroupRecord record;
        record.id = reader.id(object, "id");
        record.windowId = reader.id(object, "windowId");
        const auto location = object.value("location").toString();
        if (location != "central" && location != "pinned" && location != "autoHide") reader.fail(QCoreApplication::translate("WindowSystem", "Invalid group location."));
        record.location = location == "central" ? GroupLocation::Central
            : location == "pinned" ? GroupLocation::Pinned : GroupLocation::AutoHide;
        const auto edge = object.value("edge").toString();
        if (edge != "left" && edge != "right" && edge != "top" && edge != "bottom") reader.fail(QCoreApplication::translate("WindowSystem", "Invalid edge direction."));
        record.edge = edge == "left" ? Edge::Left : edge == "right" ? Edge::Right
            : edge == "top" ? Edge::Top : Edge::Bottom;
        record.tabs = reader.ids(object, "tabs");
        if (object.contains("stickyTabs")) {
            const auto sticky = object.value("stickyTabs");
            if (!sticky.isDouble() || sticky.toDouble() < 0 || sticky.toDouble() > double(record.tabs.size())
                || std::floor(sticky.toDouble()) != sticky.toDouble()) return failure(QCoreApplication::translate("WindowSystem", "A sticky tab count must be a bounded integer."));
            record.stickyTabs = sticky.toInt();
        }
        record.activeTab = reader.id(object, "activeTab");
        if (object.contains("edgeExtent")) {
            const auto extent = object.value("edgeExtent");
            if (!extent.isDouble() || extent.toDouble() < 32 || extent.toDouble() > 32768
                || std::floor(extent.toDouble()) != extent.toDouble()) return failure(QCoreApplication::translate("WindowSystem", "An edge extent must be a bounded integer."));
            record.edgeExtent = extent.toInt();
        } else if (record.edge == Edge::Top || record.edge == Edge::Bottom) record.edgeExtent = 170;
        if (object.contains("tabStripWidth")) {
            const auto width = object.value("tabStripWidth");
            const double pixels = width.toDouble();
            if (!width.isDouble() || std::floor(pixels) != pixels
                || (pixels != 0 && (pixels < minimumVerticalTabWidth || pixels > maximumVerticalTabWidth)))
                return failure(QCoreApplication::translate("WindowSystem", "A vertical tab bar width must be 0 or an integer from 210 to 400."));
            record.tabStripWidth = int(pixels);
        }
        if (object.contains("name")) {
            const auto name = object.value("name");
            if (!name.isString() || name.toString().size() > 256)
                return failure(QCoreApplication::translate("WindowSystem", "A tab group name must be text of at most 256 characters."));
            record.name = name.toString();
        }
        if (object.contains("folders")) {
            if (!object.value("folders").isArray())
                return failure(QCoreApplication::translate("WindowSystem", "A group's tab folders must be a list."));
            for (const auto& folderValue : object.value("folders").toArray()) {
                const auto entry = folderValue.toObject();
                TabFolderRecord folder;
                folder.id = reader.id(entry, "id");
                if (!folderValue.isObject() || !entry.value("name").isString() || !entry.value("colorId").isString()
                    || (entry.contains("icon") && !entry.value("icon").isString())
                    || !entry.value("collapsed").isBool() || entry.value("name").toString().size() > 256)
                    return failure(QCoreApplication::translate("WindowSystem", "A tab folder needs an ID, a name, a color and a collapsed flag."));
                folder.name = entry.value("name").toString(); folder.colorId = entry.value("colorId").toString();
                folder.icon = entry.value("icon").toString();
                folder.collapsed = entry.value("collapsed").toBool();
                record.folders.append(folder);
            }
        }
        if (object.contains("tabStripIconsOnly")) {
            if (!object.value("tabStripIconsOnly").isBool())
                return failure(QCoreApplication::translate("WindowSystem", "A vertical tab bar's icon mode must be a boolean."));
            record.tabStripIconsOnly = object.value("tabStripIconsOnly").toBool();
        }
        if (candidate.groups_.contains(record.id)) reader.fail(QCoreApplication::translate("WindowSystem", "Duplicate group identity."));
        candidate.groups_.insert(record.id, record);
    }
    for (const auto& value : json.value("tabs").toArray()) {
        if (!value.isObject()) return failure(QCoreApplication::translate("WindowSystem", "A tab record must be an object."));
        const auto object = value.toObject();
        TabRecord record;
        record.id = reader.id(object, "id");
        if (!object.value("title").isString()) reader.fail(QCoreApplication::translate("WindowSystem", "A tab title must be a string."));
        record.title = object.value("title").toString();
        record.panes = reader.tree(object.value("panes"));
        record.activePane = reader.id(object, "activePane");
        if (object.contains("colorId") && (!object.value("colorId").isString() || object.value("colorId").toString().size() > 128))
            return failure(QCoreApplication::translate("WindowSystem", "Invalid tab color identity."));
        record.colorId = object.value("colorId").toString();
        if (object.contains("folder")) record.folder = reader.id(object, "folder");
        for (auto key : {"openedOrder", "visitedOrder"}) {
            const auto order = object.value(key);
            if (!order.isDouble() || order.toDouble() < 0 || order.toDouble() > double(maximumTabOrder)
                || std::floor(order.toDouble()) != order.toDouble()) return failure(QCoreApplication::translate("WindowSystem", "Invalid tab ordering value."));
            (QLatin1String(key) == QLatin1String("openedOrder") ? record.openedOrder : record.visitedOrder) = quint64(order.toDouble());
        }
        for (const auto* key : {"verticalPeekSize", "horizontalPeekSize"}) {
            if (!object.contains(QLatin1String(key))) continue;
            PeekSizePolicy policy;
            const auto result = readPeekPolicy(object.value(QLatin1String(key)), policy);
            if (!result) return result;
            (QLatin1String(key) == QLatin1String("verticalPeekSize") ? record.verticalPeekSize : record.horizontalPeekSize) = policy;
        }
        if (object.contains("pinnedPosition")) {
            if (!object.value("pinnedPosition").isObject()) return failure(QCoreApplication::translate("WindowSystem", "A pinned position must be an object."));
            const auto savedObject = object.value("pinnedPosition").toObject();
            TabRecord::PinnedPosition saved;
            saved.window = reader.id(savedObject, "window"); saved.group = reader.id(savedObject, "group");
            const auto edge = savedObject.value("edge").toString();
            if (edge != "left" && edge != "right" && edge != "top" && edge != "bottom")
                return failure(QCoreApplication::translate("WindowSystem", "A pinned position has an invalid edge."));
            saved.edge = edge == "left" ? Edge::Left : edge == "right" ? Edge::Right
                : edge == "top" ? Edge::Top : Edge::Bottom;
            for (const auto* key : {"groupIndex", "tabIndex"}) {
                const auto index = savedObject.value(QLatin1String(key));
                if (!index.isDouble() || index.toDouble() < 0 || index.toDouble() > maximumRecords
                    || std::floor(index.toDouble()) != index.toDouble())
                    return failure(QCoreApplication::translate("WindowSystem", "Pinned position indices must be bounded integers."));
            }
            saved.groupIndex = savedObject.value("groupIndex").toInt();
            saved.tabIndex = savedObject.value("tabIndex").toInt();
            if (savedObject.contains("extent")) {
                const auto extent = savedObject.value("extent");
                if (!extent.isDouble() || extent.toDouble() < 32 || extent.toDouble() > 32768
                    || std::floor(extent.toDouble()) != extent.toDouble()) return failure(QCoreApplication::translate("WindowSystem", "A pinned position extent is invalid."));
                saved.extent = extent.toInt();
            }
            record.pinnedPosition = saved;
        }
        if (candidate.tabs_.contains(record.id)) reader.fail(QCoreApplication::translate("WindowSystem", "Duplicate tab identity."));
        candidate.tabs_.insert(record.id, record);
    }
    if (!reader.error.isEmpty()) return failure(reader.error);
    candidate.rebuildIndex();
    auto result = candidate.validate();
    if (!result) return result;
    candidate.revision_ = revision_ + 1;
    candidate.stateId_ = nextStateId();
    *this = std::move(candidate);
    return success();
}

} // namespace window_system
