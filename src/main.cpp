// Template Build - single-file Geode mod (original implementation).
//
// Workflow:
//   1. Build one decorated example in the editor (a block + decoration around it).
//   2. Select that whole example and press "Capture".
//   3. Select any other blocks and press "Build".
//      The captured decoration is stamped around every selected block.
//
// Colors, groups, layers, rotation and flips survive because objects are stored
// as GD save strings, so you get exactly what you captured. The template is
// remembered between sessions.

#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace geode::prelude;

namespace {
	constexpr size_t MAX_NEW_OBJECTS = 50000;

	std::vector<std::string> splitStr(std::string const& s, char delim) {
		std::vector<std::string> out;
		std::string cur;
		for (char c : s) {
			if (c == delim) {
				out.push_back(cur);
				cur.clear();
			} else {
				cur.push_back(c);
			}
		}
		out.push_back(cur);
		return out;
	}

	// Takes one object's save string (without ';'), moves it so that the anchor
	// (ax, ay) lands on the target (tx, ty), and returns it with a trailing ';'.
	std::string shiftObject(std::string const& raw, float ax, float ay, float tx, float ty) {
		auto parts = splitStr(raw, ',');
		for (size_t i = 0; i + 1 < parts.size(); i += 2) {
			if (parts[i] == "2") {
				float x = std::strtof(parts[i + 1].c_str(), nullptr);
				parts[i + 1] = fmt::format("{}", x - ax + tx);
			} else if (parts[i] == "3") {
				float y = std::strtof(parts[i + 1].c_str(), nullptr);
				parts[i + 1] = fmt::format("{}", y - ay + ty);
			}
		}
		std::string out;
		for (size_t i = 0; i < parts.size(); i++) {
			if (i) out.push_back(',');
			out += parts[i];
		}
		out.push_back(';');
		return out;
	}

	void alert(char const* msg) {
		FLAlertLayer::create("Template Build", msg, "OK")->show();
	}
}

class $modify(TemplateBuildUI, EditorUI) {
	bool init(LevelEditorLayer* layer) {
		if (!EditorUI::init(layer)) return false;

		auto capSpr = ButtonSprite::create("Capture");
		capSpr->setScale(.6f);
		auto capBtn = CCMenuItemSpriteExtra::create(
			capSpr, this, menu_selector(TemplateBuildUI::onCapture)
		);
		capBtn->setID("capture-button"_spr);

		auto buildSpr = ButtonSprite::create("Build");
		buildSpr->setScale(.6f);
		auto buildBtn = CCMenuItemSpriteExtra::create(
			buildSpr, this, menu_selector(TemplateBuildUI::onBuild)
		);
		buildBtn->setID("build-button"_spr);

		auto menu = CCMenu::create();
		menu->setID("template-build-menu"_spr);
		capBtn->setPosition({ 0.f, 0.f });
		buildBtn->setPosition({ 0.f, -32.f });
		menu->addChild(capBtn);
		menu->addChild(buildBtn);

		auto win = CCDirector::get()->getWinSize();
		menu->setPosition({ 60.f, win.height - 40.f });
		this->addChild(menu, 100);

		return true;
	}

	void onCapture(CCObject*) {
		auto selected = this->getSelectedObjects();
		if (!selected || selected->count() < 2) {
			alert("Select a block plus the decoration around it, then press Capture.");
			return;
		}

		// Bounding box center of the selection.
		float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
		for (auto obj : CCArrayExt<GameObject*>(selected)) {
			auto p = obj->getPosition();
			minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
			minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
		}
		CCPoint center = { (minX + maxX) / 2.f, (minY + maxY) / 2.f };

		// Anchor = the solid block closest to the center (fallback: any object).
		GameObject* anchor = nullptr;
		GameObject* fallback = nullptr;
		float bestSolid = 1e18f, bestAny = 1e18f;
		for (auto obj : CCArrayExt<GameObject*>(selected)) {
			auto p = obj->getPosition();
			float d = (p.x - center.x) * (p.x - center.x) + (p.y - center.y) * (p.y - center.y);
			if (obj->m_objectType == GameObjectType::Solid && d < bestSolid) {
				bestSolid = d;
				anchor = obj;
			}
			if (d < bestAny) {
				bestAny = d;
				fallback = obj;
			}
		}
		if (!anchor) anchor = fallback;
		if (!anchor) return;

		auto anchorPos = anchor->getPosition();

		std::string stored;
		size_t count = 0;
		for (auto obj : CCArrayExt<GameObject*>(selected)) {
			if (obj == anchor) continue;
			std::string s = std::string(obj->getSaveString(m_editorLayer));
			while (!s.empty() && s.back() == ';') s.pop_back();
			if (s.empty()) continue;
			stored += s;
			stored.push_back(';');
			count++;
		}

		auto mod = Mod::get();
		mod->setSavedValue<std::string>("template", stored);
		mod->setSavedValue<double>("anchor-x", anchorPos.x);
		mod->setSavedValue<double>("anchor-y", anchorPos.y);

		Notification::create(
			fmt::format("Captured {} decoration objects", count),
			NotificationIcon::Success
		)->show();
	}

	void onBuild(CCObject*) {
		auto mod = Mod::get();
		auto tmpl = mod->getSavedValue<std::string>("template");
		if (tmpl.empty()) {
			alert("No template yet. Select a decorated block and press Capture first.");
			return;
		}

		auto selected = this->getSelectedObjects();
		if (!selected || selected->count() == 0) {
			alert("Select the blocks you want to decorate, then press Build.");
			return;
		}

		float ax = (float)mod->getSavedValue<double>("anchor-x");
		float ay = (float)mod->getSavedValue<double>("anchor-y");

		std::vector<std::string> entries;
		for (auto& e : splitStr(tmpl, ';')) {
			if (!e.empty()) entries.push_back(e);
		}
		if (entries.empty()) return;

		// One stamp per distinct grid cell.
		std::set<std::pair<int, int>> done;
		std::vector<CCPoint> targets;
		for (auto obj : CCArrayExt<GameObject*>(selected)) {
			auto p = obj->getPosition();
			std::pair<int, int> cell = { (int)std::lround(p.x / 30.f), (int)std::lround(p.y / 30.f) };
			if (!done.insert(cell).second) continue;
			targets.push_back(p);
		}

		if (targets.size() * entries.size() > MAX_NEW_OBJECTS) {
			alert("That would create too many objects. Select fewer blocks.");
			return;
		}

		std::string levelString;
		for (auto const& t : targets) {
			for (auto const& e : entries) {
				levelString += shiftObject(e, ax, ay, t.x, t.y);
			}
		}

		auto created = m_editorLayer->createObjectsFromString(levelString, true, true);
		if (!created || created->count() == 0) {
			Notification::create("Nothing was created", NotificationIcon::Warning)->show();
			return;
		}

		// One undo step for the whole stamp.
		m_editorLayer->addToUndoList(UndoObject::createWithArray(created, UndoCommand::Paste), false);

		Notification::create(
			fmt::format("Placed {} objects around {} blocks", created->count(), targets.size()),
			NotificationIcon::Success
		)->show();
	}
};
