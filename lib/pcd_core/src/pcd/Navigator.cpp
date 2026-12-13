#include "pcd/Navigator.h"

#include "pcd/ConfigParser.h"

namespace pcd {

void Navigator::setConfig(const Config* cfg) {
  cfg_ = cfg;
  profile_ = 0;
  page_ = 0;
  builtinSettings_ = false;
  history_.clear();
  if (cfg_) {
    int pi = cfg_->profileIndex(cfg_->activeProfile);
    profile_ = pi < 0 ? 0 : pi;
    auto v = visiblePages();
    page_ = v.empty() ? 0 : v.front();
  }
  changed_ = true;
}

const Profile* Navigator::profile() const {
  if (!cfg_ || profile_ < 0 || profile_ >= (int)cfg_->profiles.size()) return nullptr;
  return &cfg_->profiles[profile_];
}

const Page* Navigator::page() const {
  if (builtinSettings_) return &builtinSettingsPage();
  const Profile* p = profile();
  if (!p || page_ < 0 || page_ >= (int)p->pages.size()) return nullptr;
  return &p->pages[page_];
}

std::vector<int> Navigator::visiblePages() const {
  std::vector<int> out;
  const Profile* p = profile();
  if (!p) return out;
  for (size_t i = 0; i < p->pages.size(); ++i)
    if (!p->pages[i].hidden) out.push_back((int)i);
  return out;
}

int Navigator::visiblePosition() const {
  auto v = visiblePages();
  for (size_t i = 0; i < v.size(); ++i)
    if (v[i] == page_) return (int)i;
  return -1;
}

int Navigator::visibleCount() const { return (int)visiblePages().size(); }

bool Navigator::setPage(int profile, int page) {
  if (!cfg_ || profile < 0 || profile >= (int)cfg_->profiles.size()) return false;
  const Profile& p = cfg_->profiles[profile];
  if (page < 0 || page >= (int)p.pages.size()) return false;
  if (profile == profile_ && page == page_ && !builtinSettings_) return false;
  history_.push_back(Loc{profile_, page_, builtinSettings_});
  if (history_.size() > 8) history_.erase(history_.begin());
  profile_ = profile;
  page_ = page;
  builtinSettings_ = false;
  changed_ = true;
  return true;
}

bool Navigator::next() {
  auto v = visiblePages();
  if (v.empty()) return false;
  if (builtinSettings_) return setPage(profile_, v.front());
  int pos = visiblePosition();
  int n = (int)v.size();
  if (n <= 1 && pos >= 0) return false;
  return setPage(profile_, v[(pos < 0 ? 0 : pos + 1) % n]);
}

bool Navigator::prev() {
  auto v = visiblePages();
  if (v.empty()) return false;
  if (builtinSettings_) return setPage(profile_, v.back());
  int pos = visiblePosition();
  int n = (int)v.size();
  if (n <= 1 && pos >= 0) return false;
  return setPage(profile_, v[(pos <= 0 ? n - 1 : pos - 1)]);
}

bool Navigator::home() {
  auto v = visiblePages();
  if (v.empty()) return false;
  return setPage(profile_, v.front());
}

bool Navigator::goPage(const std::string& id) {
  const Profile* p = profile();
  if (!p) return false;
  for (size_t i = 0; i < p->pages.size(); ++i)
    if (p->pages[i].id == id) return setPage(profile_, (int)i);
  return false;
}

bool Navigator::goProfile(const std::string& id) {
  if (!cfg_) return false;
  int pi = cfg_->profileIndex(id);
  if (pi < 0) return false;
  const Profile& p = cfg_->profiles[pi];
  for (size_t i = 0; i < p.pages.size(); ++i)
    if (!p.pages[i].hidden) return setPage(pi, (int)i);
  return false;
}

bool Navigator::favourite() {
  if (!cfg_ || cfg_->settings.favouriteProfile.empty()) return false;
  int pi = cfg_->profileIndex(cfg_->settings.favouriteProfile);
  if (pi < 0) return false;
  const Profile& p = cfg_->profiles[pi];
  for (size_t i = 0; i < p.pages.size(); ++i)
    if (p.pages[i].id == cfg_->settings.favouritePage || cfg_->settings.favouritePage.empty()) return setPage(pi, (int)i);
  return false;
}

bool Navigator::goSettings() {
  const Profile* p = profile();
  if (!p) return false;
  for (size_t i = 0; i < p->pages.size(); ++i)
    if (p->pages[i].kind == PageKind::Settings) return setPage(profile_, (int)i);
  if (builtinSettings_) return false;
  history_.push_back(Loc{profile_, page_, false});
  builtinSettings_ = true;
  changed_ = true;
  return true;
}

bool Navigator::back() {
  while (!history_.empty()) {
    Loc l = history_.back();
    history_.pop_back();
    if (!cfg_ || l.profile >= (int)cfg_->profiles.size()) continue;
    profile_ = l.profile;
    page_ = l.page;
    builtinSettings_ = l.builtin;
    changed_ = true;
    return true;
  }
  return false;
}

void Navigator::restore(const std::string& profileId, const std::string& pageId) {
  if (!cfg_) return;
  int pi = cfg_->profileIndex(profileId);
  if (pi < 0) return;
  const Profile& p = cfg_->profiles[pi];
  for (size_t i = 0; i < p.pages.size(); ++i) {
    if (p.pages[i].id == pageId && !p.pages[i].hidden) {
      profile_ = pi;
      page_ = (int)i;
      builtinSettings_ = false;
      changed_ = true;
      return;
    }
  }
  profile_ = pi;
  builtinSettings_ = false;
  auto v = visiblePages();
  page_ = v.empty() ? 0 : v.front();
  changed_ = true;
}

std::string Navigator::key() const {
  const Profile* p = profile();
  const Page* pg = page();
  if (!p || !pg) return "";
  return p->id + "/" + pg->id;
}

}  // namespace pcd
