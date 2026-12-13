// Profile/page navigation state (pure logic, host-tested).
#pragma once

#include <string>
#include <vector>

#include "pcd/Config.h"

namespace pcd {

class Navigator {
 public:
  void setConfig(const Config* cfg);
  // Restore a remembered location; falls back to the active profile's first visible page.
  void restore(const std::string& profileId, const std::string& pageId);

  bool next();       // wraps around visible pages
  bool prev();
  bool home();       // first visible page of the current profile
  bool favourite();
  bool goPage(const std::string& pageId);
  bool goProfile(const std::string& profileId);
  bool goSettings(); // the profile's settings page if any, else the built-in one
  bool back();

  const Profile* profile() const;
  const Page* page() const;      // the configured page (kind may be Settings)
  int profileIndex() const { return profile_; }
  int pageIndex() const { return page_; }
  // Visible-page position for the page indicator dots.
  int visiblePosition() const;
  int visibleCount() const;
  std::vector<int> visiblePages() const;
  // True when the built-in settings overlay page is shown (no settings page in profile).
  bool builtinSettings() const { return builtinSettings_; }
  std::string key() const;  // "<profile>/<page>" for persistence
  bool consumeChanged() {
    bool c = changed_;
    changed_ = false;
    return c;
  }

 private:
  bool setPage(int profile, int page);
  const Config* cfg_ = nullptr;
  int profile_ = 0, page_ = 0;
  bool builtinSettings_ = false;
  bool changed_ = true;
  struct Loc {
    int profile, page;
    bool builtin;
  };
  std::vector<Loc> history_;
};

}  // namespace pcd
