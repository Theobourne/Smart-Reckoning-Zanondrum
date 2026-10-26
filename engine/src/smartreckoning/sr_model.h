//-----------------------------------------------------------------------------
//
// SmartReckoning: a small feed-forward network (MLP) for monster direction
// prediction, loaded from the text file written by analysis/export_mlp.py.
//
// Inference is a fixed calculation (standardise, matrix products, ReLU,
// argmax), so the same weights and the same inputs always give the same
// direction. Computed in double precision here; a fixed-point version for
// bit-identical results across machines is a later step.
//
//-----------------------------------------------------------------------------

#ifndef __SR_MODEL_H__
#define __SR_MODEL_H__

#include <string>
#include <vector>

class SRMlp
{
public:
	// Returns false and fills err if the file is missing or malformed.
	bool Load( const char *path, std::string &err );

	bool Loaded( ) const { return _loaded; }
	int NumFeatures( ) const { return static_cast<int>( _mean.size( )); }
	int NumParameters( ) const;
	const std::vector<std::string> &FeatureNames( ) const { return _names; }

	// x has NumFeatures() raw (unstandardised) values; returns the class
	// label (a movement direction 0-8).
	int Predict( const float *x ) const;

private:
	struct Layer
	{
		int in = 0, out = 0;
		bool relu = false;
		std::vector<double> W;	// in * out, row-major: W[i * out + j]
		std::vector<double> b;	// out
	};

	bool _loaded = false;
	std::vector<std::string> _names;
	std::vector<double> _mean, _scale;
	std::vector<Layer> _layers;
	std::vector<int> _classes;
};

#endif	// __SR_MODEL_H__
