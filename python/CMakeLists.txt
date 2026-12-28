# Built by pip through scikit-build-core: see pyproject.toml.
find_package(Python 3.12 REQUIRED COMPONENTS Interpreter Development.Module)
find_package(pybind11 3.0 CONFIG REQUIRED)

# NO_EXTRAS: pybind11's step that strips symbols fails if the path has parentheses.
pybind11_add_module(_core NO_EXTRAS bindings.cpp)
target_link_libraries(_core PRIVATE lobsim_engine lobsim_warnings)
install(TARGETS _core DESTINATION lobsim)
