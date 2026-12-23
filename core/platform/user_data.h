#pragma once

#include <string>
#include <vector>

// Every file Inline ever writes about the user: settings, words, shortcuts, counts and logs.
std::vector<std::string> userDataFiles();

// Deletes exactly those files, then the folders if nothing else is in them. Files Inline did not create are never
// touched. Returns the paths that could not be removed.
std::vector<std::string> deleteUserData();
