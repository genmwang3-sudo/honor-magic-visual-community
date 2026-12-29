#pragma once
#include <cstddef>
#include <set>
#include <string>

// Real visible application tiles get the entire first batch before any folder
// preview is considered. No offscreen prefetch or persistent UI is introduced.
template<typename Rows,typename Primary,typename Secondary>
inline void VisitVisibleStartIcons(Rows const &rows,Primary primary,Secondary secondary){
    for(auto const &row:rows)if(!row.offscreen&&!primary(row))return;
    for(auto const &row:rows)if(!row.offscreen&&!secondary(row))return;
}
struct StartIconRetryBudget {
    static constexpr size_t Maximum=192;
    std::set<std::wstring> retried;
    bool Allow(std::wstring const &key){return retried.size()<Maximum&&retried.insert(key).second;}
    void Erase(std::wstring const &key){retried.erase(key);}
    void Clear(){retried.clear();}
};
