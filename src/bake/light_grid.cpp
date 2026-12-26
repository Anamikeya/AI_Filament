#include "bake/light_grid.h"

#include "bake/parts.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace aif::bake {

namespace {

constexpr int coefficients = 4; // Two bands: an average, and a direction (y, z, x).

// Probes inside things get the light of the valid ones round them that lie nearest.
void fill_invalid(const ProbeGrid &grid, std::vector<Probe> &probes)
{
	std::vector<char> filled(grid.probes.size());
	for (std::size_t i = 0; i < filled.size(); ++i) {
		filled[i] = grid.probes[i].valid;
	}
	for (bool again = true; again;) {
		again = false;
		std::vector<std::size_t> now;
		for (int z = 0; z < grid.nz; ++z) {
			for (int y = 0; y < grid.ny; ++y) {
				for (int x = 0; x < grid.nx; ++x) {
					const auto here = std::size_t(x + grid.nx * (y + grid.ny * z));
					if (filled[here]) {
						continue;
					}
					Probe sum;
					float total = 0;
					for (int dz = -1; dz <= 1; ++dz) {
						for (int dy = -1; dy <= 1; ++dy) {
							for (int dx = -1; dx <= 1; ++dx) {
								const int i = x + dx, j = y + dy, k = z + dz;
								if (i < 0 || j < 0 || k < 0 || i >= grid.nx || j >= grid.ny || k >= grid.nz) {
									continue;
								}
								const auto there = std::size_t(i + grid.nx * (j + grid.ny * k));
								if (!filled[there]) {
									continue;
								}
								const float w = 1.0f / float(dx * dx + dy * dy + dz * dz);
								for (std::size_t c = 0; c < 9; ++c) {
									sum.sky[c] += probes[there].sky[c] * w;
									sum.sun[c] += probes[there].sun[c] * w;
								}
								total += w;
							}
						}
					}
					if (total > 0) {
						for (std::size_t c = 0; c < 9; ++c) {
							probes[here].sky[c] = sum.sky[c] * (1 / total);
							probes[here].sun[c] = sum.sun[c] * (1 / total);
						}
						now.push_back(here);
					}
				}
			}
		}
		for (const std::size_t i : now) {
			filled[i] = 1;
			again = true;
		}
	}
}

// A place where the light is known. What the lookup gives there is a sum over its cell's eight corners.
struct Sample {
	int cell = 0;                // Its lowest corner's index.
	float in[3]{};               // Where in the cell, 0 to 1.
	float normal[coefficients]{}; // The harmonics' polynomials.
	vec3 light[2];               // Sky and sun.
	float weight[2]{};
	std::array<float, 8> corners() const
	{
		std::array<float, 8> w;
		for (std::size_t c = 0; c < 8; ++c) {
			w[c] = ((c & 1) ? in[0] : 1 - in[0]) * ((c & 2) ? in[1] : 1 - in[1]) * ((c & 4) ? in[2] : 1 - in[2]);
		}
		return w;
	}
	void facing(vec3 n)
	{
		float p[9];
		polynomial(n, p);
		std::copy_n(p, coefficients, normal);
	}
};

class Fit {
public:
	Fit(ProbeGrid &grid, float part, float rounding, double dark, int threads, const std::vector<SurfaceLight> &surfaces)
		: grid_(grid), part_(part), rounding_(rounding), threads_(threads), filled_(grid.fitted)
	{
		for (int i = 0; i < 8; ++i) {
			corner_[i] = (i & 1) + grid.nx * ((i >> 1 & 1) + grid.ny * (i >> 2 & 1));
		}
		std::vector<Sample> samples;
		samples.reserve(surfaces.size());
		for (const SurfaceLight &surface : surfaces) {
			Sample s;
			place(s, surface.at + surface.normal * grid.off_surface);
			s.facing(surface.normal);
			s.light[0] = surface.sky, s.light[1] = surface.sun;
			s.weight[0] = s.weight[1] = surface.area / (grid.spacing * grid.spacing);
			samples.push_back(s);
		}
		// Errors count by how large they are beside all the light there, as eyes and tone mapping have it, for a sun about as
		// strong as it is on a clear day.
		// Below `dark` times the mean, darkness counts as all the same: weighing it more makes the bright side of a wall pay
		// for its dark side, and the solving slow.
		double sum = 0;
		for (const Sample &s : samples) {
			sum += double(total(s.light[0], s.light[1]));
		}
		floor_ = float(dark * sum / double(std::max(samples.size(), std::size_t(1)))) + 1e-6f;
		for (Sample &s : samples) {
			const float w = relative(s.light[0], s.light[1]);
			s.weight[0] *= w;
			s.weight[1] *= w * typical_sun * typical_sun;
		}
		// Sorted by cell.
		first_.assign(grid.probes.size() + 1, 0);
		for (const Sample &s : samples) {
			++first_[std::size_t(s.cell) + 1];
		}
		for (std::size_t i = 1; i < first_.size(); ++i) {
			first_[i] += first_[i - 1];
		}
		samples_.resize(samples.size());
		std::vector<std::size_t> next = first_;
		for (const Sample &s : samples) {
			samples_[next[std::size_t(s.cell)]++] = s;
		}
	}

	// The values with the smallest sum of squared errors, by conjugate gradients; layer 0 is the sky's, 1 the sun's.
	void solve(std::size_t layer, const std::atomic<bool> *cancel)
	{
		const std::size_t size = grid_.probes.size() * coefficients;
		Values start(size), right(size), diagonal(size);
		std::vector<float> rounded(grid_.probes.size()); // What rounding (Options::grid_rounding) asks of each probe.
		each_sample([&](const Sample &s) {
			const auto w = s.corners();
			for (std::size_t c = 0; c < 8; ++c) {
				rounded[at(s, c) / coefficients] += rounding_ * rounding_ * s.weight[layer]; // However little the corner counts.
				for (std::size_t k = 0; k < coefficients; ++k) {
					const float v = w[c] * s.normal[k];
					right[at(s, c) + k] += s.light[layer] * (v * s.weight[layer]);
					diagonal[at(s, c) + k] += vec3{1, 1, 1} * (v * v * s.weight[layer]);
				}
			}
		});
		// Every probe is held to what it saw, by a part of what the surfaces ask of it (Options::grid_hold), so that what they
		// leave open stays sensible; one that no surface asks anything of keeps what it saw.
		std::vector<float> hold(grid_.probes.size());
		for (std::size_t p = 0; p < hold.size(); ++p) {
			const Harmonics &before = layer == 0 ? filled_[p].sky : filled_[p].sun;
			hold[p] = part_ * diagonal[p * coefficients].x + rounded[p] + 1e-9f;
			for (std::size_t k = 0; k < coefficients; ++k) {
				start[p * coefficients + k] = before[k];
				right[p * coefficients + k] += before[k] * hold[p];
				diagonal[p * coefficients + k] += vec3{1, 1, 1} * hold[p];
			}
		}
		const auto apply = [&](const Values &in, Values &out) {
			for (std::size_t i = 0; i < size; ++i) {
				out[i] = in[i] * hold[i / coefficients];
			}
			each_sample([&](const Sample &s) {
				const auto w = s.corners();
				vec3 sum;
				for (std::size_t c = 0; c < 8; ++c) {
					for (std::size_t k = 0; k < coefficients; ++k) {
						sum += in[at(s, c) + k] * (w[c] * s.normal[k]);
					}
				}
				sum = sum * s.weight[layer];
				for (std::size_t c = 0; c < 8; ++c) {
					for (std::size_t k = 0; k < coefficients; ++k) {
						out[at(s, c) + k] += sum * (w[c] * s.normal[k]);
					}
				}
			});
		};
		Values x = start, residual(size), scaled(size), product(size);
		apply(x, product);
		for (std::size_t i = 0; i < size; ++i) {
			residual[i] = right[i] - product[i];
			scaled[i] = residual[i] * (1 / diagonal[i].x);
		}
		Values step = scaled;
		constexpr float tolerance = 1e-6f;
		constexpr int rounds = 500;
		vec3 now = inner(residual, scaled);
		const vec3 first = now;
		const auto ratio = [](vec3 a, vec3 b) { return vec3{b.x > 0 ? a.x / b.x : 0, b.y > 0 ? a.y / b.y : 0, b.z > 0 ? a.z / b.z : 0}; };
		for (int round = 0; round < rounds && !(cancel && cancel->load()); ++round) {
			apply(step, product);
			const vec3 by = ratio(now, inner(step, product));
			for (std::size_t i = 0; i < size; ++i) {
				x[i] += step[i] * by;
				residual[i] += product[i] * by * -1.0f;
				scaled[i] = residual[i] * (1 / diagonal[i].x);
			}
			const vec3 next = inner(residual, scaled);
			if (next.x <= tolerance * first.x && next.y <= tolerance * first.y && next.z <= tolerance * first.z) {
				break;
			}
			const vec3 keep = ratio(next, now);
			for (std::size_t i = 0; i < size; ++i) {
				step[i] = scaled[i] + step[i] * keep;
			}
			now = next;
		}
		for (std::size_t p = 0; p < grid_.fitted.size(); ++p) {
			std::copy_n(x.begin() + std::ptrdiff_t(p * coefficients), coefficients, (layer == 0 ? grid_.fitted[p].sky : grid_.fitted[p].sun).begin());
		}
	}

private:
	using Values = std::vector<vec3>; // The coefficients, probe by probe.

	std::size_t at(const Sample &s, std::size_t corner) const { return std::size_t(s.cell + corner_[corner]) * coefficients; }

	// Every second slice of cells at a time, on all threads: those touch different probes, so the result is always the same.
	template <typename Work>
	void each_sample(const Work &work) const
	{
		const std::size_t slice = std::size_t(grid_.nx) * std::size_t(grid_.ny);
		for (int odd = 0; odd < 2; ++odd) {
			parallel((grid_.nz + 1 - odd) / 2, threads_, nullptr, [&](int half) {
				const std::size_t z = std::size_t(half * 2 + odd);
				for (std::size_t i = first_[z * slice]; i < first_[(z + 1) * slice]; ++i) {
					work(samples_[i]);
				}
			});
		}
	}

	static vec3 inner(const Values &a, const Values &b)
	{
		double x = 0, y = 0, z = 0;
		for (std::size_t i = 0; i < a.size(); ++i) {
			x += double(a[i].x) * double(b[i].x), y += double(a[i].y) * double(b[i].y), z += double(a[i].z) * double(b[i].z);
		}
		return {float(x), float(y), float(z)};
	}

	static constexpr float typical_sun = 10; // Its irradiance, where the sky's radiance is around 1.
	static float total(vec3 sky, vec3 sun) { return brightness(sky) + typical_sun * brightness(sun); }
	float relative(vec3 sky, vec3 sun) const
	{
		const float b = total(sky, sun) + floor_;
		return 1 / (b * b);
	}

	void place(Sample &s, vec3 point) const
	{
		const vec3 g = (point - grid_.origin) * (1 / grid_.spacing);
		const float at[3]{g.x, g.y, g.z};
		const int size[3]{grid_.nx, grid_.ny, grid_.nz};
		int cell[3];
		for (int a = 0; a < 3; ++a) {
			const float in = std::clamp(at[a], 0.0f, float(size[a] - 1));
			cell[a] = std::min(int(in), size[a] - 2);
			s.in[a] = in - float(cell[a]);
		}
		s.cell = cell[0] + grid_.nx * (cell[1] + grid_.ny * cell[2]);
	}

	ProbeGrid &grid_;
	float part_; // Options::grid_hold.
	float rounding_;
	int threads_;
	int corner_[8];
	float floor_ = 1; // Below this, darkness is all the same.
	std::vector<Sample> samples_;
	std::vector<std::size_t> first_; // Of each cell's samples.
	std::vector<Probe> filled_;
};

} // namespace

bool make_pixel_grid(const std::vector<SurfaceLight> &surfaces, const Options &options, ProbeGrid &grid, int threads, const std::atomic<bool> *cancel, bool sun_only, double dark)
{
	grid.off_surface = std::max(options.grid_off_surface, 0.0f) * grid.spacing;
	grid.fitted = grid.probes;
	fill_invalid(grid, grid.fitted);
	if (options.grid_fit && std::min({grid.nx, grid.ny, grid.nz}) >= 2) {
		Fit fit(grid, std::max(options.grid_hold, 0.0f), std::max(options.grid_rounding, 0.0f), dark, threads, surfaces);
		if (!sun_only) {
			fit.solve(0, cancel);
		}
		fit.solve(1, cancel);
	}
	return !(cancel && cancel->load());
}

bool make_pixel_grid(const Room &room, const Options &options, const Lightmap &map, const std::vector<char> &lit, ProbeGrid &grid, int threads,
	const std::atomic<bool> *cancel, bool sun_only)
{
	// The light on the surfaces, from the lightmap.
	std::vector<SurfaceLight> surfaces;
	for (const Chart &c : map.charts) {
		const Face face = face_of(room.boxes[std::size_t(c.box)], c.face);
		const float area = length(face.edge_u) * length(face.edge_v) / float((c.width - 1) * (c.height - 1));
		// About four samples across a cell are enough.
		const int skip = std::max(int(options.texels_per_metre * grid.spacing / 4), 1);
		for (int y = std::min(skip / 2, c.height / 2); y < c.height; y += skip) {
			for (int x = std::min(skip / 2, c.width / 2); x < c.width; x += skip) {
				const std::size_t texel = std::size_t(c.y + y) * std::size_t(map.width) + std::size_t(c.x + x);
				if (lit[texel]) {
					surfaces.push_back({face.origin + face.edge_u * (float(x) / float(c.width - 1)) + face.edge_v * (float(y) / float(c.height - 1)), face.normal,
						area * float(skip * skip), map.sky[texel], map.sun[texel]});
				}
			}
		}
	}
	return make_pixel_grid(surfaces, options, grid, threads, cancel, sun_only);
}
LightGrid light_grid(const ProbeGrid &grid, vec3 sun, float sky_strength)
{
	LightGrid out;
	out.origin = grid.origin;
	out.spacing = grid.spacing;
	out.nx = grid.nx, out.ny = grid.ny, out.nz = grid.nz;
	out.off_surface = grid.off_surface;
	const std::size_t count = grid.fitted.size();
	out.light.resize(count * 3);
	for (std::size_t i = 0; i < count; ++i) {
		const int x = int(i % std::size_t(grid.nx)), y = int(i / std::size_t(grid.nx) % std::size_t(grid.ny)), z = int(i / std::size_t(grid.nx) / std::size_t(grid.ny));
		for (std::size_t c = 0; c < coefficients; ++c) {
			const vec3 v = grid.fitted[i].sky[c] * sky_strength + grid.fitted[i].sun[c] * sun;
			out.light[out.texel(x, y, z, 0)][c] = v.x, out.light[out.texel(x, y, z, 1)][c] = v.y, out.light[out.texel(x, y, z, 2)][c] = v.z;
		}
	}
	return out;
}

LightLayers light_layers(const Baked &baked)
{
	if (!baked.finished) {
		throw std::runtime_error("a bake that was cancelled has no light to draw with");
	}
	LightLayers out;
	const ProbeGrid &grid = baked.probes;
	out.shape = light_grid(grid, {}, 0);
	const std::size_t count = grid.fitted.size();
	for (std::size_t i = 0; i < baked.objects.size(); ++i) {
		if (baked.objects[i].valid) {
			out.own.push_back(std::uint32_t(i));
		}
	}
	const auto add = [&](const auto &probe, const auto &object) {
		LightLayers::Layer layer;
		layer.grid.resize(count * 3);
		for (std::size_t i = 0; i < count; ++i) {
			const int x = int(i % std::size_t(grid.nx)), y = int(i / std::size_t(grid.nx) % std::size_t(grid.ny)), z = int(i / std::size_t(grid.nx) / std::size_t(grid.ny));
			const Harmonics &from = probe(i);
			for (std::size_t c = 0; c < coefficients; ++c) {
				layer.grid[out.shape.texel(x, y, z, 0)][c] = from[c].x, layer.grid[out.shape.texel(x, y, z, 1)][c] = from[c].y, layer.grid[out.shape.texel(x, y, z, 2)][c] = from[c].z;
			}
		}
		for (const std::uint32_t i : out.own) {
			layer.objects.push_back(object(i));
		}
		out.layers.push_back(std::move(layer));
	};
	add([&](std::size_t i) -> const Harmonics & { return grid.fitted[i].sky; }, [&](std::size_t i) -> const Harmonics & { return baked.objects[i].sky; });
	add([&](std::size_t i) -> const Harmonics & { return grid.fitted[i].sun; }, [&](std::size_t i) -> const Harmonics & { return baked.objects[i].sun; });
	for (const LampLight &lamp : baked.lamps) {
		add([&](std::size_t i) -> const Harmonics & { return lamp.fitted[i]; }, [&](std::size_t i) -> const Harmonics & { return lamp.objects[i]; });
	}
	out.shape.light.clear();
	return out;
}

void LightLayers::mix(const std::vector<vec3> &strengths, LightGrid &grid, std::vector<Harmonics> &objects) const
{
	std::vector<std::array<float, 4>> kept = std::move(grid.light); // Its memory is used again.
	grid = shape;
	grid.light = std::move(kept);
	const std::size_t row = std::size_t(shape.nx) * std::size_t(shape.ny); // Of one colour's slab, in every slice.
	grid.light.assign(row * 3 * std::size_t(shape.nz), {});
	objects.assign(own.size(), {});
	for (std::size_t l = 0; l < std::min(layers.size(), strengths.size()); ++l) {
		const Layer &layer = layers[l];
		const vec3 strength = strengths[l];
		const float by_colour[3]{strength.x, strength.y, strength.z};
		if (by_colour[0] == 0 && by_colour[1] == 0 && by_colour[2] == 0) {
			continue;
		}
		for (std::size_t i = 0; i < grid.light.size(); ++i) {
			const float s = by_colour[i / row % 3];
			for (std::size_t c = 0; c < 4; ++c) {
				grid.light[i][c] += layer.grid[i][c] * s;
			}
		}
		for (std::size_t i = 0; i < objects.size(); ++i) {
			for (std::size_t k = 0; k < 9; ++k) {
				objects[i][k] += layer.objects[i][k] * strength;
			}
		}
	}
}

vec3 look_up(const LightGrid &grid, vec3 point, vec3 normal)
{
	const vec3 g = (point + normal * grid.off_surface - grid.origin) * (1 / grid.spacing);
	const float at[3]{g.x, g.y, g.z}, facing[4]{1, normal.y, normal.z, normal.x};
	const int size[3]{grid.nx, grid.ny, grid.nz};
	int cell[3];
	float in[3];
	for (int a = 0; a < 3; ++a) {
		const float inside = std::clamp(at[a], 0.0f, float(size[a] - 1));
		cell[a] = std::clamp(int(inside), 0, std::max(size[a] - 2, 0));
		in[a] = inside - float(cell[a]);
	}
	float light[3]{};
	for (int c = 0; c < 8; ++c) {
		const int x = std::min(cell[0] + (c & 1), grid.nx - 1), y = std::min(cell[1] + (c >> 1 & 1), grid.ny - 1), z = std::min(cell[2] + (c >> 2 & 1), grid.nz - 1);
		const float w = ((c & 1) ? in[0] : 1 - in[0]) * ((c & 2) ? in[1] : 1 - in[1]) * ((c & 4) ? in[2] : 1 - in[2]);
		for (int colour = 0; colour < 3; ++colour) {
			for (std::size_t k = 0; k < 4; ++k) {
				light[colour] += w * grid.light[grid.texel(x, y, z, colour)][k] * facing[k];
			}
		}
	}
	return {std::max(light[0], 0.0f), std::max(light[1], 0.0f), std::max(light[2], 0.0f)};
}

} // namespace aif::bake
