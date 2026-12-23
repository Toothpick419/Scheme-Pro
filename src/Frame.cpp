#include "Frame.h"

#include <algorithm>
#include <stdexcept>

namespace Frame {
    namespace {
        int depth_to_root(const CompileEnv* environment)
        {
            int depth = 0;
            while (environment->parent) {
                environment = environment->parent;
                ++depth;
            }
            return depth;
        }
    }

    CompileEnv::CompileEnv() : parent(nullptr) {}

    CompileEnv::CompileEnv(CompileEnv* parent, const std::vector<std::string>& local)
        : parent(parent), local_vars(local) {}

    std::pair<int, int> CompileEnv::resolve(const std::string& name) const
    {
        int depth = 0;
        const CompileEnv* environment = this;
        while (environment) {
            const auto found = std::find(environment->local_vars.begin(),
                                         environment->local_vars.end(), name);
            if (found != environment->local_vars.end())
                return {depth, static_cast<int>(found - environment->local_vars.begin())};
            environment = environment->parent;
            ++depth;
        }

        const int root_depth = depth_to_root(this);
        const CompileEnv* root = this;
        while (root->parent) root = root->parent;
        const auto alias = root->introduced_aliases.find(name);
        if (alias != root->introduced_aliases.end()) {
            const auto found = std::find(root->local_vars.begin(), root->local_vars.end(),
                                         alias->second);
            if (found != root->local_vars.end())
                return {root_depth, static_cast<int>(found - root->local_vars.begin())};
        }
        return {-1, -1};
    }

    std::pair<int, int> CompileEnv::add(const std::string& name)
    {
        const int index = static_cast<int>(local_vars.size());
        local_vars.push_back(name);
        return {0, index};
    }

    void CompileEnv::remove_last()
    {
        if (local_vars.empty())
            throw std::logic_error("Cannot remove an empty compile-time frame");
        local_vars.pop_back();
    }

    bool CompileEnv::is_global() const
    {
        return parent == nullptr;
    }

    void CompileEnv::add_alias(const std::string& introduced, const std::string& original)
    {
        CompileEnv* root = this;
        while (root->parent) root = root->parent;
        root->introduced_aliases.insert_or_assign(introduced, original);
    }

    Env::Env(std::shared_ptr<Env> enclosing) : parent(std::move(enclosing)) {}

    Datum_Utility::Datum Env::get(int depth, int index) const
    {
        if (depth < 0 || index < 0) {
            throw std::out_of_range("Negative lexical address in Env::get");
        }
        const Env* current = this;
        for (int i = 0; i < depth; ++i) {
            if (!current->parent) {
                throw std::out_of_range("Lexical depth out of range in Env::get");
            }
            current = current->parent.get();
        }
        if (static_cast<size_t>(index) >= current->values.size()) {
            throw std::out_of_range("Variable slot out of range in Env::get");
        }
        return current->values[static_cast<size_t>(index)];
    }

    void Env::set(int depth, int index, Datum_Utility::Datum value)
    {
        if (depth < 0 || index < 0) {
            throw std::out_of_range("Negative lexical address in Env::set");
        }
        Env* current = this;
        for (int i = 0; i < depth; ++i) {
            if (!current->parent) {
                throw std::out_of_range("Lexical depth out of range in Env::set");
            }
            current = current->parent.get();
        }
        if (static_cast<size_t>(index) >= current->values.size()) {
            throw std::out_of_range("Variable slot out of range in Env::set");
        }
        current->values[static_cast<size_t>(index)] = std::move(value);
    }

    void Env::add(Datum_Utility::Datum value)
    {
        values.push_back(std::move(value));
    }
}
