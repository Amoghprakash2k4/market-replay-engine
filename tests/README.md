# tests

GoogleTest tests, in folders that mirror `engine/`. Add each new file to
`CMakeLists.txt`. `make test` runs them optimised; `make asan` runs them under
AddressSanitizer and UndefinedBehaviorSanitizer.
